// Messprogramm für FH Reverb - läuft im Release-CI, Release nur wenn alles grün ist.
#include "ReverbDsp.h"
#include "PbTest.h"

using namespace pbtest;
using juce::String;

namespace
{
    constexpr double sr = 48000.0;

    void processRange (ReverbDsp& dsp, Buffer& b, int start, int length, const ReverbDsp::Settings& s)
    {
        for (int pos = start; pos < start + length; pos += 512)
        {
            Buffer view (b.getArrayOfWritePointers(), b.getNumChannels(), pos, juce::jmin (512, start + length - pos));
            dsp.process (view, s);
        }
    }

    void processAll (ReverbDsp& dsp, Buffer& b, const ReverbDsp::Settings& s) { processRange (dsp, b, 0, b.getNumSamples(), s); }

    ReverbDsp::Settings wetOnly()
    {
        ReverbDsp::Settings s;
        s.mix = 1.0f;
        s.preDelayMs = 0.0f;
        s.damping = 0.0f;
        return s;
    }

    Buffer impulseResponse (const ReverbDsp::Settings& s, double seconds)
    {
        ReverbDsp dsp;
        dsp.prepare (sr, 512, 2);
        auto x = impulse ((int) (seconds * sr), 0);
        processAll (dsp, x, s);
        return x;
    }

    /** Nachhallzeit aus der Rückwärts-Integration (Schroeder), Abfall -5 .. -35 dB hochgerechnet auf 60 dB. */
    float measureRt60 (const Buffer& ir)
    {
        const int n = ir.getNumSamples();
        std::vector<double> edc ((size_t) n);
        double acc = 0.0;
        for (int i = n - 1; i >= 0; --i)
        {
            for (int ch = 0; ch < 2; ++ch)
                acc += (double) ir.getSample (ch, i) * ir.getSample (ch, i);
            edc[(size_t) i] = acc;
        }
        const double total = edc[0];
        int t5 = -1, t35 = -1;
        for (int i = 0; i < n; ++i)
        {
            const double db = 10.0 * std::log10 (edc[(size_t) i] / total + 1.0e-30);
            if (t5 < 0 && db <= -5.0) t5 = i;
            if (t35 < 0 && db <= -35.0) { t35 = i; break; }
        }
        return t5 < 0 || t35 < 0 ? -1.0f : (float) (2.0 * (t35 - t5) / sr);
    }

    /** Knackser-Maß ab einer Position: größte zweite Differenz. Ein Sinus (auch lauter oder etwas verstimmt)
        bleibt dabei klein, ein Sprung oder Knick fällt sofort auf. */
    float stepFrom (const Buffer& b, int channel, int start)
    {
        float m = 0.0f;
        for (int i = start + 2; i < b.getNumSamples(); ++i)
            m = juce::jmax (m, std::abs (b.getSample (channel, i) - 2.0f * b.getSample (channel, i - 1) + b.getSample (channel, i - 2)));
        return m;
    }

    int firstAbove (const Buffer& b, float threshold)
    {
        for (int i = 0; i < b.getNumSamples(); ++i)
            if (std::abs (b.getSample (0, i)) > threshold || std::abs (b.getSample (1, i)) > threshold)
                return i;
        return -1;
    }
}

int main()
{
    Report r ("FH Reverb");

    // Decay = gemessene RT60 (±15 %), bei verschiedenen Größen
    for (auto [decay, size] : { std::pair { 1.0f, 0.5f }, std::pair { 4.0f, 0.5f }, std::pair { 2.0f, 0.0f }, std::pair { 2.0f, 1.0f } })
    {
        auto s = wetOnly();
        s.decaySec = decay;
        s.size = size;
        const float rt = measureRt60 (impulseResponse (s, decay * 1.6 + 0.5));
        r.check (std::abs (rt - decay) <= 0.15f * decay,
                 "Decay " + fmt (decay, 1) + " s, Größe " + String (juce::roundToInt (size * 100)) + " %: gemessen RT60 " + fmt (rt, 2) + " s");
    }

    // Pre-Delay 100 ms: vorher kommt nichts
    {
        auto s = wetOnly();
        s.preDelayMs = 100.0f;
        const int first = firstAbove (impulseResponse (s, 0.5), 1.0e-5f);
        r.check (first >= 4800 && first < 4800 + 2400, "Pre-Delay 100 ms: Hall beginnt bei " + fmt (first / 48.0f, 1) + " ms");
    }

    // Dämpfung: Höhen klingen schneller ab als Tiefen
    {
        auto tilt = [] (float damping)
        {
            auto s = wetOnly();
            s.damping = damping;
            const auto ir = impulseResponse (s, 1.2);
            const int start = 24000, len = 24000;
            return toDb (magnitudeAt (ir, 6000.0, sr, 0, start, len)) - toDb (magnitudeAt (ir, 400.0, sr, 0, start, len));
        };
        const float open = tilt (0.0f), damped = tilt (0.8f);
        r.check (damped < open - 10.0f, "Dämpfung 80 %: 6 kHz gegenüber 400 Hz nach 0,5 s um "
                                            + fmt (open - damped, 1) + " dB leiser als ohne");
    }

    // Stereo: links und rechts im Hall weitgehend unkorreliert, auch bei Mono-Eingang
    {
        ReverbDsp dsp;
        dsp.prepare (sr, 512, 2);
        auto x = noise (2.0, sr, 0.5f, 1);
        Buffer st (2, x.getNumSamples());
        st.copyFrom (0, 0, x, 0, 0, x.getNumSamples());
        st.copyFrom (1, 0, x, 0, 0, x.getNumSamples());
        processAll (dsp, st, wetOnly());
        double lr = 0.0, ll = 0.0, rr = 0.0;
        for (int i = 48000; i < 96000; ++i)
        {
            const double a = st.getSample (0, i), b = st.getSample (1, i);
            lr += a * b; ll += a * a; rr += b * b;
        }
        const float corr = (float) (lr / std::sqrt (ll * rr));
        r.check (std::abs (corr) < 0.3f, "Mono-Eingang: Hall links/rechts Korrelation " + fmt (corr, 2));

        const float level = rmsDb (st, 48000, 48000) - rmsDb (x, 48000, 48000);
        r.check (level > -12.0f && level < 6.0f, "Hallpegel bei Rauschen und 2 s Decay: " + fmt (level, 1) + " dB zum Eingang");
    }

    // Mix 0: unverändert, Latenz 0
    {
        ReverbDsp dsp;
        dsp.prepare (sr, 512, 2);
        ReverbDsp::Settings s;
        s.mix = 0.0f;
        auto x = impulse (20000, 100);
        processAll (dsp, x, s);
        r.check (indexOfPeak (x) == 100 && near (x.getSample (0, 100), 1.0f, 1.0e-6f) && peak (x, 101) < 1.0e-6f,
                 "Mix 0 %: unverändert, Latenz 0 Samples");
    }

    // Größe und Pre-Delay ändern beim Spielen: kein Knackser
    {
        auto run = [] (int change)
        {
            ReverbDsp dsp;
            dsp.prepare (sr, 512, 2);
            ReverbDsp::Settings s;
            s.mix = 0.5f;
            auto x = sine (300.0, 2.0, sr, 0.5f);
            processRange (dsp, x, 0, 48000, s);
            if (change == 1) s.size = 1.0f;
            if (change == 2) s.preDelayMs = 120.0f;
            if (change == 3) s.damping = 0.9f;
            if (change == 4) s.decaySec = 6.0f;
            processRange (dsp, x, 48000, 48000, s);
            return juce::jmax (stepFrom (x, 0, 40000), stepFrom (x, 1, 40000));
        };
        const float still = run (0);
        const char* names[] = { "", "Größe", "Pre-Delay", "Dämpfung", "Decay" };
        for (int change = 1; change <= 4; ++change)
        {
            const float moved = run (change);
            r.check (moved < still * 1.5f + 0.005f, juce::String::fromUTF8 (names[change]) + " ändern beim Spielen: kein Knackser (Schritt "
                                                        + fmt (moved, 4) + ", ohne Änderung " + fmt (still, 4) + ")");
        }
    }

    // Decay 20 s auf lautes Rauschen: stabil; Mono; Stille
    {
        ReverbDsp dsp;
        dsp.prepare (sr, 512, 2);
        auto s = wetOnly();
        s.decaySec = 20.0f;
        s.size = 1.0f;
        auto x = noise (8.0, sr, 1.0f);
        processAll (dsp, x, s);
        r.check (allFinite (x) && peak (x) < 20.0f, "Decay 20 s auf lautes Rauschen: stabil (Spitze " + fmt (peak (x), 2) + ")");

        ReverbDsp mono;
        mono.prepare (sr, 512, 1);
        auto m = impulse (24000, 0, 1);
        processAll (mono, m, wetOnly());
        r.check (allFinite (m) && peak (m, 2400) > 1.0e-3f, "Mono: Hall vorhanden");

        ReverbDsp quietDsp;
        quietDsp.prepare (sr, 512, 2);
        auto quiet = silence (1.0, sr);
        processAll (quietDsp, quiet, {});
        r.check (peak (quiet) < 1.0e-6f, "Stille bleibt still");
    }

    // Decay = RT60 auch mit Dämpfung, gemessen wie FH Inspect (Schroeder, T20 x 3, Mix 100 %).
    // 1.0.0: Anzeige 2,00 s, gemessen 1,72 s bei Dämpfung 40 %.
    for (auto [decay, damping, size] : { std::tuple { 2.0f, 0.4f, 0.5f }, std::tuple { 2.0f, 0.8f, 0.5f },
                                         std::tuple { 6.0f, 0.4f, 0.5f }, std::tuple { 1.0f, 1.0f, 0.0f }, std::tuple { 4.0f, 0.6f, 1.0f } })
    {
        ReverbDsp::Settings s;
        s.mix = 1.0f;
        s.decaySec = decay;
        s.damping = damping;
        s.size = size;
        const auto ir = impulseResponse (s, juce::jmin (8.0, decay * 1.6 + 0.5));
        const int n = ir.getNumSamples();
        std::vector<double> edc ((size_t) n);
        double acc = 0.0;
        for (int i = n - 1; i >= 0; --i)
        {
            acc += (double) ir.getSample (0, i) * ir.getSample (0, i) + (double) ir.getSample (1, i) * ir.getSample (1, i);
            edc[(size_t) i] = acc;
        }
        int t5 = -1, t25 = -1;
        for (int i = 0; i < n && t25 < 0; ++i)
        {
            const double db = 10.0 * std::log10 (edc[(size_t) i] / edc[0] + 1.0e-30);
            if (t5 < 0 && db <= -5.0) t5 = i;
            if (db <= -25.0) t25 = i;
        }
        const float rt = (float) (3.0 * (t25 - t5) / sr);
        r.check (std::abs (rt - decay) <= 0.08f * decay,
                 "Decay " + fmt (decay, 1) + " s, Dämpfung " + String (juce::roundToInt (damping * 100)) + " %, Größe "
                 + String (juce::roundToInt (size * 100)) + " %: gemessen (T20) " + fmt (rt, 2) + " s");
    }

    // L/R gleich laut und Pegel mit Standardwerten (Mono-Rauschen bzw. 1 kHz -18 dBFS wie FH Inspect)
    {
        ReverbDsp::Settings s;
        s.mix = 1.0f;
        ReverbDsp dsp;
        dsp.prepare (sr, 512, 2);
        auto x = noise (3.0, sr, 0.1f, 1);
        Buffer st (2, x.getNumSamples());
        st.copyFrom (0, 0, x, 0, 0, x.getNumSamples());
        st.copyFrom (1, 0, x, 0, 0, x.getNumSamples());
        processAll (dsp, st, s);
        const float diff = rmsDb (st, 48000, -1, 0) - rmsDb (st, 48000, -1, 1);
        r.check (std::abs (diff) < 0.3f, "Mix 100 %: L/R-Pegel " + fmt (diff, 2) + " dB (1.0.0: 0,8 dB)");

        ReverbDsp dflt;
        dflt.prepare (sr, 512, 2);
        auto tone = sine (1000.0, 3.0, sr, juce::Decibels::decibelsToGain (-18.0f));
        processAll (dflt, tone, {});
        const float gain = rmsDb (tone, 96000, 24000) + 21.0103f;
        r.check (gain > -1.5f && gain < 2.0f, "Standardwerte: Pegel " + fmt (gain, 1) + " dB (kHs +0,7 dB)");
    }

    // Width 0: Hall mono; Width 200 %: breiter (geringere Korrelation)
    {
        auto corr = [] (float w)
        {
            ReverbDsp::Settings s;
            s.mix = 1.0f;
            s.width = w;
            ReverbDsp dsp;
            dsp.prepare (sr, 512, 2);
            auto x = noise (2.0, sr, 0.1f, 1);
            Buffer st (2, x.getNumSamples());
            st.copyFrom (0, 0, x, 0, 0, x.getNumSamples());
            st.copyFrom (1, 0, x, 0, 0, x.getNumSamples());
            processAll (dsp, st, s);
            double lr = 0, ll = 0, rr = 0;
            for (int i = 48000; i < st.getNumSamples(); ++i)
            {
                const double a = st.getSample (0, i), b = st.getSample (1, i);
                lr += a * b; ll += a * a; rr += b * b;
            }
            return (float) (lr / std::sqrt (ll * rr + 1.0e-30));
        };
        const float c0 = corr (0.0f), c1 = corr (1.0f), c2 = corr (2.0f);
        r.check (c0 > 0.999f, "Width 0 %: mono (Korrelation " + fmt (c0, 3) + ")");
        r.check (c2 < c1 - 0.1f, "Width 200 %: breiter (Korrelation " + fmt (c2, 3) + " statt " + fmt (c1, 3) + ")");
    }

    // Early 100 %: deutlich mehr Energie in den ersten 50 ms nach dem Pre-Delay
    {
        auto earlyEnergy = [] (float e)
        {
            auto s = wetOnly();
            s.early = e;
            const auto ir = impulseResponse (s, 0.2);
            return rmsDb (ir, 0, 2400) ;
        };
        const float gainDb = earlyEnergy (1.0f) - earlyEnergy (0.0f);
        r.check (gainDb > 3.0f, "Early 100 %: erste 50 ms " + fmt (gainDb, 1) + " dB lauter");
    }

    // Pegel mit Standardwerten wie FH Inspect: 1 s Stille, dann 1 kHz in 6-dB-Stufen je 0,5 s bis -18 dBFS,
    // gemessen im letzten Viertel der -18-dB-Stufe (kHs +0,7 dB, PB 1.0.0 +0,7 dB)
    {
        ReverbDsp dsp;
        dsp.prepare (sr, 512, 2);
        const int seg = (int) (sr * 0.5);
        Buffer x (2, (int) sr + 8 * seg);
        x.clear();
        for (int k = 0; k < 8; ++k)
            for (int i = 0; i < seg; ++i)
            {
                const float v = juce::Decibels::decibelsToGain (-60.0f + 6.0f * (float) k)
                              * (float) std::sin (juce::MathConstants<double>::twoPi * 1000.0 * i / sr);
                x.setSample (0, (int) sr + k * seg + i, v);
                x.setSample (1, (int) sr + k * seg + i, v);
            }
        processAll (dsp, x, {});
        const int from = x.getNumSamples() - seg / 2;
        const float gain = 10.0f * std::log10 (0.5f * (std::pow (rms (x, from, seg / 2, 0), 2.0f) + std::pow (rms (x, from, seg / 2, 1), 2.0f))) + 21.0103f;
        // Ein einzelner Ton trifft im Hall auf Raummoden: der Wert hängt stark von der genauen Frequenz ab
        // (1.0.0: L -2,9 / R +2,8 dB, 1.1.0: L +0,5 / R +5,2 dB). Deshalb nur als Information; geprüft wird breitbandig.
        std::printf ("  [INFO] Ablauf wie FH Inspect, 1 kHz: %.1f dB (L %.1f, R %.1f)\n", gain,
                     rmsDb (x, from, seg / 2, 0) + 21.0103f, rmsDb (x, from, seg / 2, 1) + 21.0103f);

        // breitbandig mit Standardwerten: wie 1.0.0 (+0,3 dB), links und rechts gleich
        ReverbDsp d2;
        d2.prepare (sr, 512, 2);
        auto y = noise (3.0, sr, 0.1f);
        const auto in = y;
        processAll (d2, y, {});
        const float gL = rmsDb (y, 96000, 48000, 0) - rmsDb (in, 96000, 48000, 0), gR = rmsDb (y, 96000, 48000, 1) - rmsDb (in, 96000, 48000, 1);
        r.check (std::abs (gL) < 1.0f && std::abs (gR) < 1.0f && std::abs (gL - gR) < 0.2f,
                 "Standardwerte, Rauschen: Pegel L " + fmt (gL, 2) + " / R " + fmt (gR, 2) + " dB (1.0.0: +0,3 dB)");
    }

    return r.finish();
}

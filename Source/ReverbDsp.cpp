#include "ReverbDsp.h"

namespace
{
    // Grundlängen der 8 Leitungen (ms, teilerfremd verteilt) und der Diffusoren je Seite
    constexpr float baseMs[ReverbDsp::numLines] = { 29.7f, 37.1f, 41.1f, 43.7f, 53.3f, 59.9f, 67.7f, 73.1f };
    constexpr float diffuserMs[2][4] = { { 4.77f, 3.59f, 12.73f, 9.31f }, { 4.93f, 3.71f, 12.37f, 9.67f } };
    constexpr float minScale = 0.35f, maxScale = 1.6f;

    // Ausgänge: zwei orthogonale Vorzeichenmuster -> links und rechts unkorreliert
    constexpr float outL[ReverbDsp::numLines] = { 1, -1, 1, -1, 1, -1, 1, -1 };
    constexpr float outR[ReverbDsp::numLines] = { 1, 1, -1, -1, 1, 1, -1, -1 };
    // Einspeisung orthogonal zu beiden Ausgangsmustern (auch je Hälfte): der erste Durchlauf landet nicht
    // nur links, dadurch sind L und R gleich laut (1.0.0 speiste im Muster von links ein: L 0,8 dB lauter)
    constexpr float inSign[ReverbDsp::numLines] = { 1, -1, -1, 1, 1, -1, -1, 1 };

    // frühe Reflexionen je Seite (ms bei Größe 100 %), Pegel und Vorzeichen
    constexpr float earlyMs[2][6] = { { 4.3f, 9.7f, 15.1f, 21.9f, 29.3f, 38.7f }, { 5.9f, 11.3f, 17.9f, 24.1f, 33.1f, 43.3f } };
    constexpr float earlyGain[6] = { 0.9f, -0.75f, 0.62f, 0.5f, -0.4f, 0.3f };

    float scaleFor (float size) { return minScale + (maxScale - minScale) * juce::jlimit (0.0f, 1.0f, size); }
}

float ReverbDsp::dampingHz (float damping)
{
    return 20000.0f * std::pow (1500.0f / 20000.0f, juce::jlimit (0.0f, 1.0f, damping));
}

float ReverbDsp::internalDecay (float decaySec, float damping, float meanLineSamples, double sr)
{
    if (damping <= 0.001f || meanLineSamples < 1.0f)
        return decaySec;

    // Modell: weißer Impuls, je Frequenz exponentieller Abfall = 60 dB/T + Dämpfung je Durchlauf x Durchläufe/s
    // Bänder logarithmisch verteilt (20 Hz .. Nyquist), Gewicht = Bandbreite: unten fein genug für starke Dämpfung
    static constexpr int bins = 40;
    const float G = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * juce::jmin (dampingHz (damping), (float) sr * 0.45f) / (float) sr);
    const float passesPerSec = (float) sr / meanLineSamples;
    const float nyquist = (float) sr * 0.5f;
    float extraDbPerSec[bins], weight[bins];   // Abfall je Band und Anfangsenergie (schon einmal gedämpft)
    for (int j = 0; j < bins; ++j)
    {
        auto edge = [&] (float pos) { return 20.0f * std::pow (nyquist / 20.0f, pos / (float) bins); };
        const float f = edge ((float) j + 0.5f);
        const float w = juce::MathConstants<float>::twoPi * f / (float) sr;
        const float re = 1.0f - (1.0f - G) * std::cos (w), im = (1.0f - G) * std::sin (w);
        const float h = G / std::sqrt (re * re + im * im);
        extraDbPerSec[j] = passesPerSec * -20.0f * std::log10 (h);
        weight[j] = h * h * (edge ((float) j + 1.0f) - edge ((float) j));
    }

    // gemessene RT60 (Schroeder-Integral, -5 .. -25 dB, x3) für eine innere Abklingzeit
    auto measured = [&] (float inner)
    {
        double k[bins], total = 0.0;
        for (int j = 0; j < bins; ++j)
        {
            k[j] = (60.0 / inner + extraDbPerSec[j]) * std::log (10.0) / 10.0;   // Energie-Abfall je s
            total += weight[j] / k[j];
        }
        auto timeAt = [&] (double db)
        {
            double lo = 0.0, hi = 4.0 * inner;
            for (int it = 0; it < 32; ++it)
            {
                const double t = 0.5 * (lo + hi);
                double e = 0.0;
                for (int j = 0; j < bins; ++j)
                    e += weight[j] * std::exp (-k[j] * t) / k[j];
                (10.0 * std::log10 (e / total) > db ? lo : hi) = t;
            }
            return 0.5 * (lo + hi);
        };
        return (float) (3.0 * (timeAt (-25.0) - timeAt (-5.0)));
    };

    float inner = decaySec;
    for (int it = 0; it < 8; ++it)
    {
        inner = juce::jlimit (decaySec, 60.0f, inner * decaySec / juce::jmax (0.01f, measured (inner)));
    }
    return inner;
}

void ReverbDsp::prepare (double sr, int, int)
{
    sampleRate = sr;
    const float msToSamples = (float) sr / 1000.0f;

    for (auto& p : preDelay)
        p.allocate ((int) std::ceil ((maxPreDelayMs + earlySpanMs) * msToSamples) + 2);

    for (int side = 0; side < 2; ++side)
        for (size_t k = 0; k < 4; ++k)
        {
            diffusers[side][k].delay = juce::jmax (1, (int) std::round (diffuserMs[side][k] * msToSamples));
            diffusers[side][k].line.allocate (diffusers[side][k].delay + 1);
        }

    for (size_t k = 0; k < lines.size(); ++k)
        lines[k].allocate ((int) std::ceil (baseMs[k] * maxScale * msToSamples) + 4);

    sizeCoef = 1.0 - std::exp (-1.0 / (0.3 * sr));   // Größe gleitet mit ~300 ms
    for (auto* v : { &dryGain, &wetGain, &decay, &width, &early })
        v->reset (sr, 0.05);
    lastDecayIn = -1.0f;
    preDelaySamples.reset (sr, 0.4);   // Pre-Delay gleitet langsam (sonst stark verstimmtes Rutschen)

    reset();
}

void ReverbDsp::reset()
{
    for (auto& p : preDelay) p.clear();
    for (auto& side : diffusers)
        for (auto& d : side)
            d.line.clear();
    for (auto& l : lines) l.clear();
    damp.fill (0.0f);
    writePos = 0;
    firstBlock = true;
}

void ReverbDsp::process (juce::AudioBuffer<float>& buffer, const Settings& s)
{
    const float m = juce::jlimit (0.0f, 1.0f, s.mix);
    const double targetScale = scaleFor (s.size);
    preDelaySamples.setTargetValue (juce::jlimit (0.0f, maxPreDelayMs, s.preDelayMs) * (float) sampleRate / 1000.0f);
    dryGain.setTargetValue (juce::jmin (1.0f, 2.0f * (1.0f - m)));
    wetGain.setTargetValue (juce::jmin (1.0f, 2.0f * m));
    width.setTargetValue (juce::jlimit (0.0f, 2.0f, s.width));
    early.setTargetValue (juce::jlimit (0.0f, 1.0f, s.early));
    // Dämpfung 0 = Filter ganz aus, damit Decay genau der RT60 entspricht
    dampG = s.damping <= 0.001f ? 1.0f
                                : 1.0f - std::exp (-juce::MathConstants<float>::twoPi
                                                   * juce::jmin (dampingHz (s.damping), (float) sampleRate * 0.45f) / (float) sampleRate);

    const float msToSamples = (float) sampleRate / 1000.0f;

    // Ziel-Längen ganzzahlig: im Ruhezustand liest jede Leitung ohne Interpolation (sonst würden die Höhen
    // bei jedem Durchlauf gedämpft und der Hall klänge kürzer als eingestellt). Beim Ändern gleiten sie dorthin.
    std::array<float, numLines> targetDelay {};
    for (size_t k = 0; k < lines.size(); ++k)
        targetDelay[k] = std::round (baseMs[k] * (float) targetScale * msToSamples);

    // Decay = gemessene RT60: innere Abklingzeit nur neu rechnen, wenn sich etwas geändert hat
    {
        float meanLine = 0.0f;
        for (auto d : targetDelay)
            meanLine += d / (float) numLines;
        const float decayIn = juce::jlimit (0.2f, 20.0f, s.decaySec), dampingIn = juce::jlimit (0.0f, 1.0f, s.damping);
        if (decayIn != lastDecayIn || dampingIn != lastDampingIn || meanLine != lastMeanLine)
        {
            lastInternal = internalDecay (decayIn, dampingIn, meanLine, sampleRate);
            lastDecayIn = decayIn;
            lastDampingIn = dampingIn;
            lastMeanLine = meanLine;
        }
        decay.setTargetValue (lastInternal);
    }

    if (firstBlock)
    {
        lineDelay = targetDelay;
        earlyScale = (float) targetScale;
        for (auto* v : { &preDelaySamples, &dryGain, &wetGain, &decay, &width, &early })
            v->setCurrentAndTargetValue (v->getTargetValue());
        firstBlock = false;
    }

    const int n = buffer.getNumSamples();
    const bool stereo = buffer.getNumChannels() > 1;
    auto* l = buffer.getWritePointer (0);
    auto* r = stereo ? buffer.getWritePointer (1) : nullptr;

    std::array<float, numLines> gain {};
    auto updateGains = [&]
    {
        // pro Durchlauf so viel leiser, dass nach decay Sekunden -60 dB erreicht sind
        const float rt60Samples = decay.getCurrentValue() * (float) sampleRate;
        for (size_t k = 0; k < lines.size(); ++k)
            gain[k] = std::pow (10.0f, -3.0f * lineDelay[k] / rt60Samples);
    };
    updateGains();

    std::array<float, numLines>& delay = lineDelay;

    for (int i = 0; i < n; ++i)
    {
        if ((i & 31) == 0 && i > 0)
            updateGains();

        for (size_t k = 0; k < lines.size(); ++k)
            if (delay[k] != targetDelay[k])
            {
                delay[k] += (targetDelay[k] - delay[k]) * (float) sizeCoef;
                if (std::abs (targetDelay[k] - delay[k]) < 1.0e-3f)
                    delay[k] = targetDelay[k];
            }

        decay.skip (1);
        const float pd = preDelaySamples.getNextValue();
        const float dg = dryGain.getNextValue(), wg = wetGain.getNextValue();
        const float wd = width.getNextValue(), er = early.getNextValue();
        earlyScale += ((float) targetScale - earlyScale) * (float) sizeCoef;

        const float inL = l[i], inR = stereo ? r[i] : inL;
        float diffused[2] = { inL, inR };
        float earlyOut[2] = { 0.0f, 0.0f };
        for (int side = 0; side < 2; ++side)
        {
            preDelay[side].data[(size_t) (writePos & preDelay[side].mask)] = diffused[side];
            if (er > 1.0e-4f)
                for (int t = 0; t < 6; ++t)
                    earlyOut[side] += earlyGain[t] * preDelay[side].read (writePos, pd + earlyMs[side][t] * earlyScale * msToSamples);
            float x = preDelay[side].read (writePos, pd);
            for (auto& ap : diffusers[side])
                x = ap.process (x, writePos);
            diffused[side] = x;
        }

        std::array<float, numLines> v;
        float sum = 0.0f;
        for (size_t k = 0; k < lines.size(); ++k)
        {
            const float raw = lines[k].read (writePos, delay[k]);
            damp[k] += dampG * (raw - damp[k]);
            v[k] = damp[k];
            sum += v[k];
        }

        // Householder-Matrix: verlustfrei, verteilt jede Leitung auf alle anderen
        const float h = sum * (2.0f / (float) numLines);
        float wetL = 0.0f, wetR = 0.0f;
        for (size_t k = 0; k < lines.size(); ++k)
        {
            const float injected = inSign[k] * 0.5f * (k < 4 ? diffused[0] : diffused[1]);
            lines[k].data[(size_t) (writePos & lines[k].mask)] = gain[k] * (v[k] - h) + injected;
            wetL += outL[k] * v[k];
            wetR += outR[k] * v[k];
        }
        wetL = 0.3f * wetL + 0.5f * er * earlyOut[0];
        wetR = 0.3f * wetR + 0.5f * er * earlyOut[1];

        // Width über Mitte/Seite: 0 = mono, 1 = unverändert, 2 = doppelte Seite
        const float mid = 0.5f * (wetL + wetR), sideSig = 0.5f * (wetL - wetR) * wd;
        wetL = mid + sideSig;
        wetR = mid - sideSig;

        l[i] = dg * inL + wg * wetL;
        if (stereo)
            r[i] = dg * inR + wg * wetR;

        ++writePos;
        writePos &= 0x3fffffff;
    }
}

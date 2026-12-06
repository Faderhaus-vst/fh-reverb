#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <vector>

/** DSP von FH Reverb: ein schlichter Raumhall (Feedback-Delay-Netz mit 8 Leitungen) mit Größe, Decay,
    Pre-Delay, Dämpfung und Mix. Ohne Latenz; Decay ist die RT60-Zeit (Abfall um 60 dB). */
class ReverbDsp
{
public:
    struct Settings
    {
        float size = 0.5f;        // 0..1: Raumgröße (Länge der Leitungen)
        float decaySec = 2.0f;    // RT60 in Sekunden, 0,2 .. 20
        float preDelayMs = 20.0f; // 0 .. 250 ms
        float damping = 0.4f;     // 0..1: Höhen klingen schneller ab
        float mix = 0.3f;         // 0..1, bei 50 % trocken und Hall voll
        float width = 1.0f;       // 0 = Hall mono .. 1 = normal .. 2 = extra breit
        float early = 0.0f;       // 0..1: Anteil der frühen Reflexionen
    };

    static constexpr float maxPreDelayMs = 250.0f;
    static constexpr float earlySpanMs = 80.0f;   // Platz für die frühen Reflexionen hinter dem Pre-Delay

    /** Innere Abklingzeit, damit die breitbandig gemessene RT60 (Schroeder, T20 wie FH Inspect) dem
        eingestellten Decay entspricht: die Dämpfung lässt die Höhen schneller abklingen und verkürzt
        sonst die gemessene Zeit (1.0.0: Anzeige 2,00 s, gemessen 1,72 s). */
    static float internalDecay (float decaySec, float damping, float meanLineSamples, double sampleRate);
    static constexpr int numLines = 8;

    /** Eckfrequenz der Dämpfung in Hz. */
    static float dampingHz (float damping);

    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();
    void process (juce::AudioBuffer<float>&, const Settings&);

private:
    struct Line
    {
        std::vector<float> data;
        int mask = 0;
        float read (int writePos, float delay) const
        {
            // ganzzahliger und gebrochener Teil getrennt, damit große Schreibpositionen nicht ungenau werden
            const int whole = (int) delay;
            const float f = delay - (float) whole;
            const float a = data[(size_t) ((writePos - whole) & mask)], b = data[(size_t) ((writePos - whole - 1) & mask)];
            return a + f * (b - a);
        }
        void allocate (int samples) { const int n = juce::nextPowerOfTwo (samples + 4); data.assign ((size_t) n, 0.0f); mask = n - 1; }
        void clear() { std::fill (data.begin(), data.end(), 0.0f); }
    };

    struct Allpass
    {
        Line line;
        int delay = 1;
        float process (float x, int writePos)
        {
            const float delayed = line.data[(size_t) ((writePos - delay) & line.mask)];
            const float v = x + 0.6f * delayed;
            line.data[(size_t) (writePos & line.mask)] = v;
            return delayed - 0.6f * v;
        }
    };

    double sampleRate = 44100.0;
    int writePos = 0;
    bool firstBlock = true;

    Line preDelay[2];
    std::array<Allpass, 4> diffusers[2];
    std::array<Line, numLines> lines;
    std::array<float, numLines> damp {};
    float dampG = 1.0f;

    std::array<float, numLines> lineDelay {};   // aktuelle Länge je Leitung in Samples
    double sizeCoef = 0.0;
    float earlyScale = 1.0f;                    // Größe für die frühen Reflexionen, gleitet wie die Leitungen
    float lastDecayIn = -1.0f, lastDampingIn = -1.0f, lastMeanLine = -1.0f, lastInternal = 2.0f;
    juce::SmoothedValue<float> preDelaySamples { 0.0f }, dryGain { 1.0f }, wetGain { 0.0f }, decay { 2.0f },
                               width { 1.0f }, early { 0.0f };
};

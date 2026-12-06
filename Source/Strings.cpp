// FH Reverb: Wörterbuch Englisch/Deutsch (Schlüssel, Englisch, Deutsch). Anleitung: FH Kit\I18N.md.
// Preset-Namen: Schlüssel = bisheriger deutscher Name (steht so in gespeicherten Projekten), nie ändern.
#include "PbI18n.h"

const pb::i18n::Table& pb::i18n::pluginStrings()
{
    static const Table table {
        // Parameter
        { "param.size",     "Size",      "Größe" },
        { "param.decay",    "Decay",     "Decay" },
        { "param.predelay", "Pre-Delay", "Pre-Delay" },
        { "param.damping",  "Damping",   "Dämpfung" },
        { "param.mix",      "Mix",       "Mix" },
        { "param.width",    "Width",     "Width" },
        { "param.early",    "Early",     "Early" },

        // Anzeige
        { "label.highs",    "HIGHS",     "HÖHEN" },

        // Preset-Kategorien (Raum, Gesang, Kreativ kommen aus dem Kit)
        { "Lang", "Long", "Lang" },

        // Werks-Presets
        { "Hauch von Raum",  "Touch of Room",    "Hauch von Raum" },
        { "Kleiner Raum",    "Small Room",       "Kleiner Raum" },
        { "Raum dunkel",     "Dark Room",        "Raum dunkel" },
        { "Drum-Raum",       "Drum Room",        "Drum-Raum" },
        { "Snare-Platte",    "Snare Plate",      "Snare-Platte" },
        { "Dröhnende Kick",  "Booming Kick",     "Dröhnende Kick" },
        { "Gesang Platte",   "Vocal Plate",      "Gesang Platte" },
        { "Gesang Halle",    "Vocal Hall",       "Gesang Halle" },
        { "Ballade",         "Ballad",           "Ballade" },
        { "Lang und dunkel", "Long and Dark",    "Lang und dunkel" },
        { "Kathedrale",      "Cathedral",        "Kathedrale" },
        { "Hallwand",        "Wall of Reverb",   "Hallwand" },
        { "Nur Hall",        "Reverb Only",      "Nur Hall" },
        { "Unendlich",       "Infinite",         "Unendlich" },
    };
    return table;
}

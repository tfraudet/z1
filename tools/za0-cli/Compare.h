// SPDX-License-Identifier: MIT
//
// Analysis of a reference recording against a ZA0 rendering of the same program.
//
// The public demo recordings of the factory programs are musical phrases with unknown notes,
// velocities and gain (and lossy encoding), so only robust, level-independent features are
// compared: the tuning of the notes (found by harmonic salience, polyphony allowed), the long-term spectrum in 1/3-octave
// bands (normalised to the total energy), its tilt and its centroid.
#pragma once

#include <array>
#include <string>
#include <vector>

namespace za0::compare {

/// Reads a PCM (16/24/32-bit integer) or float WAV file, mixed down to mono.
bool readWav (const std::string& path, std::vector<float>& mono, int& rate, std::string& error);

struct Analysis
{
    static constexpr int kBands = 24;                 // 1/3 octaves from 63 Hz to 12.5 kHz
    static double bandCentre (int b);

    double rmsDb = -200.0;                            // dBFS of the active part
    std::array<double, kBands> bands {};              // dB relative to the total band energy
    double tiltDbPerOctave = 0.0;                     // least-squares slope of `bands`
    double centroidHz = 0.0;                          // spectral centroid
    std::vector<int> notes;                           // main notes (MIDI 36-96), ascending, up to 12
    double medianNote = 0.0;                          // register: median of the detected notes
    int tuningFrames = 0;                             // frames with a clear strongest note
    double tuningCents = 0.0;                         // median deviation from equal temperament
    bool pitched() const noexcept { return tuningFrames >= 20; }
};

Analysis analyse (const std::vector<float>& mono, int rate);

struct Comparison
{
    double spectralDistanceDb = 0.0;                  // RMS difference of the spectral envelopes
    std::array<double, Analysis::kBands> envelope {}; // ZA0 - reference per band, dB (NaN: not compared)
    double tiltDifference = 0.0;                      // ZA0 - reference, dB per octave
    double centroidOctaves = 0.0;                     // log2 (ZA0 / reference)
    double tuningDifferenceCents = 0.0;               // ZA0 - reference (pitched programs only)
};

Comparison compare (const Analysis& reference, const Analysis& za0);

} // namespace za0::compare

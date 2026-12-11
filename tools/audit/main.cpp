// Knob audit: for every control, render the same note at the knob's low and high setting
// and measure how different the two results are (spectrogram distance in dB).
#include "Engine.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <chrono>
#include <functional>
using namespace juce;

static var deepCopy (const var& v) { return JSON::parse (JSON::toString (v, true)); }
static void setPath (var& root, std::initializer_list<var> path, var value)
{
    var cur = root; std::vector<var> p (path);
    for (size_t i = 0; i + 1 < p.size(); ++i) cur = p[i].isInt() ? cur[(int) p[i]] : cur[Identifier (p[i].toString())];
    cur.getDynamicObject()->setProperty (Identifier (p.back().toString()), value);
}
struct Note { double on, off; int n; };
static const double SR = 48000;
static AudioBuffer<float> renderPatch (const var& state, std::vector<Note> notes, double secs, double* ms = nullptr, int blockSize = 256, std::function<void (ds::Engine&, int)> hook = nullptr)
{
    ds::Engine e; e.prepare (SR, blockSize);
    e.setPending (ds::parseState (state));
#ifdef ENGINE_V1
    e.updateReverbIR ((float) (double) state["fx"]["reverb"].getProperty ("decay", 1.8));
    Thread::sleep (60);
#endif
    int total = (int) (secs * SR);
    AudioBuffer<float> out (2, total), b (2, blockSize);
    auto t0 = std::chrono::steady_clock::now();
    for (int pos = 0; pos < total; pos += blockSize)
    {
        int n = std::min (blockSize, total - pos);
        e.setTransport (140, pos / SR * 140 / 60, true);
        if (hook) hook (e, pos);
        b.clear();
        for (auto& nt : notes)
        {
            int a = (int) (nt.on * SR), o = (int) (nt.off * SR);
            if (a >= pos && a < pos + n) e.noteOn (nt.n, 0.9f);
            if (o >= pos && o < pos + n) e.noteOff (nt.n);
        }
        e.render (b.getWritePointer (0), b.getWritePointer (1), n);
#ifdef ENGINE_V1
        e.postProcess (b, n);
#endif
        for (int c = 0; c < 2; ++c) out.copyFrom (c, pos, b, c, 0, n);
    }
    if (ms) *ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
    return out;
}
// log-band spectrogram in dB
static std::vector<std::vector<float>> spec (const AudioBuffer<float>& a)
{
    const int order = 10, n = 1 << order, hop = n / 2, bands = 22;
    dsp::FFT fft (order); dsp::WindowingFunction<float> win ((size_t) n, dsp::WindowingFunction<float>::hann);
    std::vector<std::vector<float>> out;
    std::vector<float> buf ((size_t) n * 2);
    for (int p = 0; p + n <= a.getNumSamples(); p += hop)
    {
        for (int i = 0; i < n; ++i) buf[(size_t) i] = 0.5f * (a.getSample (0, p + i) + a.getSample (1, p + i));
        std::fill (buf.begin() + n, buf.end(), 0.0f);
        win.multiplyWithWindowingTable (buf.data(), (size_t) n);
        fft.performFrequencyOnlyForwardTransform (buf.data());
        std::vector<float> row ((size_t) bands, 0.0f);
        for (int k = 1; k < n / 2; ++k)
        {
            float f = k * (float) SR / n; if (f < 30) continue;
            int bnd = jlimit (0, bands - 1, (int) (std::log2 (f / 30.0f) / std::log2 (20000.0f / 30.0f) * bands));
            row[(size_t) bnd] += buf[(size_t) k] * buf[(size_t) k];
        }
        for (auto& r : row) r = 10 * std::log10 (r / (n * n / 16.0f) + 1e-12f);
        out.push_back (row);
    }
    return out;
}
static float dist (const AudioBuffer<float>& a, const AudioBuffer<float>& b)
{
    auto A = spec (a), B = spec (b); double sum = 0; int cnt = 0; const float fl = -70;
    for (size_t t = 0; t < std::min (A.size(), B.size()); ++t)
        for (size_t k = 0; k < A[t].size(); ++k)
        {
            float x = std::max (fl, A[t][k]), y = std::max (fl, B[t][k]);
            if (x <= fl && y <= fl) continue;
            sum += std::abs (x - y); ++cnt;
        }
    return cnt ? (float) (sum / cnt) : 0.0f;
}
static float rmsDb (const AudioBuffer<float>& a, double t0 = 0.2, double t1 = 1.2)
{
    int s = (int) (t0 * SR), n = (int) ((t1 - t0) * SR);
    float r = 0.5f * (a.getRMSLevel (0, s, n) + a.getRMSLevel (1, s, n));
    return Decibels::gainToDecibels (r, -120.0f);
}
static float peakDb (const AudioBuffer<float>& a) { return Decibels::gainToDecibels (a.getMagnitude (0, a.getNumSamples()), -120.0f); }
static void writeWav (const AudioBuffer<float>& a, const String& path)
{
    File f (path); f.deleteFile();
    WavAudioFormat fmt;
    std::unique_ptr<AudioFormatWriter> w (fmt.createWriterFor (new FileOutputStream (f), SR, 2, 24, {}, 0));
    if (w) w->writeFromAudioSampleBuffer (a, 0, a.getNumSamples());
}

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI init;
    var base = JSON::parse (File (argv[1]).loadFileAsString());
    String mode = argc > 2 ? argv[2] : "audit";
    // a drawn wave: lopsided zig-zag
    setPath (base, { "osc", 0, "strokes" }, JSON::parse ("[[[0,0.15],[0.22,0.85],[0.4,0.35],[0.62,0.7],[1,0.2]]]"));
    setPath (base, { "osc", 1, "strokes" }, JSON::parse ("[[[0,0.9],[0.5,0.9],[0.5,0.1],[1,0.1]]]"));
    setPath (base, { "osc", 2, "strokes" }, JSON::parse ("[[[0,0.1],[1,0.9]]]"));

    struct T { String name; std::function<void (var&)> setup; std::function<void (var&, bool hi)> set; std::vector<Note> notes; };
    std::vector<T> tests;
    std::vector<Note> one { { 0.05, 1.3, 36 } }, legato { { 0.05, 0.9, 36 }, { 0.6, 1.3, 48 } };
    auto add = [&] (String name, std::initializer_list<var> path, double lo, double hi, std::function<void (var&)> setup = nullptr, std::vector<Note> notes = {})
    {
        std::vector<var> p (path);
        tests.push_back ({ name, setup, [p, lo, hi] (var& s, bool h)
        {
            var cur = s; for (size_t i = 0; i + 1 < p.size(); ++i) cur = p[i].isInt() ? cur[(int) p[i]] : cur[Identifier (p[i].toString())];
            cur.getDynamicObject()->setProperty (Identifier (p.back().toString()), h ? hi : lo);
        }, notes.empty() ? one : notes });
    };
    auto fxOn = [] (const char* id) { return [id] (var& s) { setPath (s, { "fx", id, "on" }, true); }; };
    add ("OSC Level", { "osc", 0, "level" }, 0.1, 1.0);
    add ("OSC Level (3 oscs, 5 voices)", { "osc", 0, "level" }, 0.1, 1.0, [] (var& s) { for (int i = 0; i < 3; ++i) { setPath (s, { "osc", i, "on" }, true); setPath (s, { "osc", i, "uni" }, 5); } });
    add ("OSC Fine", { "osc", 0, "fine" }, -100, 100, [] (var& s) { setPath (s, { "osc", 1, "on" }, true); });
    add ("OSC Voices", { "osc", 0, "uni" }, 1, 7);
    add ("OSC Spread", { "osc", 0, "spread" }, 0, 1, [] (var& s) { setPath (s, { "osc", 0, "uni" }, 5); });
    add ("OSC WT Pos (Sweep on, fold .6)", { "osc", 0, "pos" }, 0, 1, [] (var& s) { setPath (s, { "osc", 0, "warp", "fold" }, 0.6); setPath (s, { "osc", 0, "sweep" }, true); });
    add ("OSC WT Pos (2 drawn frames)", { "osc", 0, "pos" }, 0, 1, [] (var& s) { var fk = s["osc"][0]["fk"]; fk.getArray()->set (15, JSON::parse ("[[[0,0.9],[0.5,0.9],[0.5,0.1],[1,0.1]]]")); });
    for (auto* k : { "squig", "fold", "drive", "crush" }) add (String ("WARP ") + k, { "osc", 0, "warp", k }, 0, 1);
    for (auto* k : { "bend", "left", "right" }) add (String ("WARP ") + k, { "osc", 0, "warp", k }, -1, 1);
    for (auto* k : { "squig", "fold", "bend", "drive", "crush" }) add (String ("WARP ") + k + " @frame 4", { "osc", 0, "warp", k }, 0, 1, [] (var& s) { setPath (s, { "osc", 0, "pos" }, 0.2); setPath (s, { "osc", 0, "sweep" }, false); });
    add ("MASTER Drive", { "master", "drive" }, 0, 1);
    add ("MASTER Volume", { "master", "vol" }, 0.3, 1.0);
    add ("MASTER Volume (3 oscs, 5 voices)", { "master", "vol" }, 0.3, 1.0, [] (var& s) { for (int i = 0; i < 3; ++i) { setPath (s, { "osc", i, "on" }, true); setPath (s, { "osc", i, "uni" }, 5); } });
    add ("MASTER Glide (overlapping notes)", { "master", "glide" }, 0, 0.8, nullptr, legato);
    add ("AMP Attack", { "amp", "a" }, 0.001, 1.0);
    add ("AMP Decay", { "amp", "d" }, 0.005, 2.0, [] (var& s) { setPath (s, { "amp", "s" }, 0.2); });
    add ("AMP Sustain", { "amp", "s" }, 0.0, 1.0);
    add ("AMP Release", { "amp", "r" }, 0.005, 1.0);
    add ("VIB Amount", { "plfo", "amt" }, 0, 1200);
    add ("VIB Speed", { "plfo", "rate" }, 0.3, 15, [] (var& s) { setPath (s, { "plfo", "amt" }, 100); });
    add ("FILTER Cutoff", { "filt", "cutoff" }, 100, 18000);
    add ("FILTER Reso", { "filt", "res" }, 0, 1, [] (var& s) { setPath (s, { "filt", "cutoff" }, 800); });
    add ("FILTER LFO Amount", { "filt", "lamt" }, 0, 5, [] (var& s) { setPath (s, { "filt", "cutoff" }, 500); });
    add ("FILTER LFO Speed (free)", { "filt", "rate" }, 0.3, 15, [] (var& s) { setPath (s, { "filt", "cutoff" }, 500); setPath (s, { "filt", "lamt" }, 2.5); setPath (s, { "filt", "sync" }, false); });
    add ("FILTER LFO Speed (sync)", { "filt", "div" }, 0, 8, [] (var& s) { setPath (s, { "filt", "cutoff" }, 500); setPath (s, { "filt", "lamt" }, 2.5); });
    auto fenv = [] (var& s) { setPath (s, { "filt", "cutoff" }, 250); setPath (s, { "filt", "mode" }, "env"); };
    add ("FILTER ENV Attack", { "filt", "ea" }, 0.001, 1.0, fenv);
    add ("FILTER ENV Decay", { "filt", "ed" }, 0.005, 2.0, fenv);
    add ("FILTER ENV Sustain", { "filt", "es" }, 0, 1, fenv);
    add ("FILTER ENV Release", { "filt", "er" }, 0.005, 2.0, [] (var& s) { setPath (s, { "filt", "cutoff" }, 250); setPath (s, { "filt", "mode" }, "env"); setPath (s, { "filt", "es" }, 1.0); setPath (s, { "amp", "r" }, 1.0); });
    add ("FILTER ENV Amount", { "filt", "eamt" }, 0, 6, fenv);
    for (auto* k : { "rate", "depth", "fb", "metal", "mix" }) add (String ("PHASER ") + k, { "fx", "phaser", k }, 0, 1, fxOn ("phaser"));
    for (auto* k : { "rate", "depth", "mix" }) add (String ("FLANGER ") + k, { "fx", "flanger", k }, 0, 1, fxOn ("flanger"));
    add ("FLANGER fb", { "fx", "flanger", "fb" }, -1, 1, fxOn ("flanger"));
    add ("CHORUS rate", { "fx", "chorus", "rate" }, 0.05, 6, fxOn ("chorus"));
    for (auto* k : { "depth", "mix" }) add (String ("CHORUS ") + k, { "fx", "chorus", k }, 0, 1, fxOn ("chorus"));
    std::vector<Note> stab { { 0.05, 0.35, 36 } };
    auto dly = [] (var& s) { setPath (s, { "fx", "delay", "on" }, true); setPath (s, { "fx", "delay", "mix" }, 0.5); setPath (s, { "fx", "delay", "sync" }, false); };
    auto rvb = [] (var& s) { setPath (s, { "fx", "reverb", "on" }, true); setPath (s, { "fx", "reverb", "mix" }, 0.5); };
    add ("DELAY time", { "fx", "delay", "time" }, 0.03, 1.2, dly, stab);
    add ("DELAY decay", { "fx", "delay", "fb" }, 0, 0.95, dly, stab);
    add ("DELAY tone", { "fx", "delay", "tone" }, 0, 1, dly, stab);
    add ("DELAY mix", { "fx", "delay", "mix" }, 0, 1, fxOn ("delay"), stab);
#ifndef ENGINE_V1
    add ("DELAY sync division", { "fx", "delay", "div" }, 0, 8, [] (var& s) { setPath (s, { "fx", "delay", "on" }, true); setPath (s, { "fx", "delay", "mix" }, 0.5); setPath (s, { "fx", "delay", "sync" }, true); }, stab);
    add ("FILTER 24 dB switch", { "filt", "s24" }, 0, 1, [] (var& s) { setPath (s, { "filt", "cutoff" }, 600); });
#endif
    add ("REVERB decay", { "fx", "reverb", "decay" }, 0.2, 10, rvb, stab);
    add ("REVERB predelay", { "fx", "reverb", "size" }, 0, 1, rvb, stab);
    add ("REVERB tone", { "fx", "reverb", "tone" }, 0, 1, rvb, stab);
    add ("REVERB mix", { "fx", "reverb", "mix" }, 0, 1, fxOn ("reverb"), stab);
    for (int m = 0; m < 3; ++m)
        add ("MOD " + String (m + 1) + " depth (on cutoff)", { "routes", 0, "depth" }, 0, 1, [m] (var& s) { setPath (s, { "filt", "cutoff" }, 300); setPath (s, { "routes" }, JSON::parse ("[{\"src\":" + String (m) + ",\"path\":[\"filt\",\"cutoff\"],\"depth\":0}]")); });

    if (mode == "audit")
    {
        printf ("%-36s %8s %8s %8s\n", "knob", "change", "lvl lo", "lvl hi");
        for (auto& t : tests)
        {
            var lo = deepCopy (base), hi = deepCopy (base);
            if (t.setup) { t.setup (lo); t.setup (hi); }
            t.set (lo, false); t.set (hi, true);
            auto a = renderPatch (lo, t.notes, 2.4), b = renderPatch (hi, t.notes, 2.4);
            float d = dist (a, b);
            printf ("%-36s %7.1f  %7.1f  %7.1f  %s\n", t.name.toRawUTF8(), d, rmsDb (a), rmsDb (b), d < 1.5f ? "<-- WEAK" : "");
        }
    }
    if (mode == "quality")
    {
        // 1) aliasing: a high saw with full drive. Everything that is not a harmonic of the note is aliasing.
        {
            var s = deepCopy (base);
            setPath (s, { "osc", 0, "strokes" }, JSON::parse ("[[[0,0.1],[1,0.9]]]"));
            setPath (s, { "master", "drive" }, 1.0); setPath (s, { "filt", "cutoff" }, 18000); setPath (s, { "filt", "res" }, 0.0);
            for (int note : { 72, 84, 96 })
            {
                auto a = renderPatch (s, { { 0.05, 2.3, note } }, 2.4);
                const int order = 16, n = 1 << order; dsp::FFT fft (order); dsp::WindowingFunction<float> win ((size_t) n, dsp::WindowingFunction<float>::blackmanHarris);
                std::vector<float> buf ((size_t) n * 2, 0.0f);
                for (int i = 0; i < n; ++i) buf[(size_t) i] = a.getSample (0, 20000 + i);
                win.multiplyWithWindowingTable (buf.data(), (size_t) n); fft.performFrequencyOnlyForwardTransform (buf.data());
                double f0 = 440.0 * std::pow (2.0, (note - 69) / 12.0), harm = 0, other = 0;
                for (int k = 8; k < n / 2; ++k)
                {
                    if (k * SR / n > 16000.0) break;   // judge the range people actually hear
                    double f = k * SR / n, r = f / f0, d = std::abs (r - std::round (r)) * f0 / (SR / n);
                    (d <= 6 ? harm : other) += (double) buf[(size_t) k] * buf[(size_t) k];
                }
                printf ("aliasing, note %d full drive: %.1f dB below the signal\n", note, 10 * std::log10 (harm / (other + 1e-30)));
            }
        }
        // 2) zipper: a pure low sine while a knob is dragged (the UI sends steps). Energy above 8 kHz is zipper noise.
        for (int which = 0; which < 2; ++which)
        {
            var s = deepCopy (base);
            setPath (s, { "osc", 0, "strokes" }, JSON::parse ("[[[0,0.5],[0.0625,0.653],[0.125,0.783],[0.1875,0.87],[0.25,0.9],[0.3125,0.87],[0.375,0.783],[0.4375,0.653],[0.5,0.5],[0.5625,0.347],[0.625,0.217],[0.6875,0.13],[0.75,0.1],[0.8125,0.13],[0.875,0.217],[0.9375,0.347],[1,0.5]]]"));
            setPath (s, { "master", "drive" }, 0.0); setPath (s, { "filt", "res" }, 0.3); setPath (s, { "filt", "cutoff" }, 300);
            int last = -1;
            auto a = renderPatch (s, { { 0.05, 2.3, 36 } }, 2.4, nullptr, 256, [&] (ds::Engine& e, int pos)
            {
                int step = (int) (pos / SR * 1000 / 30);
                if (step == last) return; last = step;
                var t = deepCopy (s); double sw = 0.5 - 0.5 * std::cos (pos / SR * 9.0);
                if (which == 0) setPath (t, { "filt", "cutoff" }, 150.0 * std::pow (2.0, 3.0 * sw)); else setPath (t, { "master", "vol" }, 0.3 + 0.6 * sw);
                e.setPending (ds::parseState (t));
            });
            dsp::IIR::Filter<float> hp; hp.coefficients = dsp::IIR::Coefficients<float>::makeHighPass (SR, 8000.0, 0.707f);
            dsp::IIR::Filter<float> hp2; hp2.coefficients = hp.coefficients;
            double eh = 0, et = 0;
            for (int i = 9600; i < a.getNumSamples() - 9600; ++i) { float x = a.getSample (0, i), y = hp2.processSample (hp.processSample (x)); eh += (double) y * y; et += (double) x * x; }
            printf ("zipper noise while dragging %s: %.1f dB below the signal\n", which == 0 ? "Cutoff" : "Volume", 10 * std::log10 (et / (eh + 1e-30)));
        }
        // 3) wavetable morph smoothness: mod sweeping fold on a low note; same measure on a 3 kHz-limited patch
        {
            var s = deepCopy (base);
            setPath (s, { "master", "drive" }, 0.0); setPath (s, { "filt", "cutoff" }, 700); setPath (s, { "filt", "s24" }, false);
            setPath (s, { "osc", 0, "warp", "fold" }, 0.2);
            setPath (s, { "mods", 0, "div" }, 3);
            setPath (s, { "routes" }, JSON::parse ("[{\"src\":0,\"path\":[\"osc\",0,\"warp\",\"fold\"],\"depth\":0.8}]"));
            auto a = renderPatch (s, { { 0.05, 2.3, 36 } }, 2.4);
            dsp::IIR::Filter<float> hp; hp.coefficients = dsp::IIR::Coefficients<float>::makeHighPass (SR, 9000.0, 0.707f);
            dsp::IIR::Filter<float> hp2; hp2.coefficients = hp.coefficients;
            double eh = 0, et = 0;
            for (int i = 9600; i < a.getNumSamples() - 9600; ++i) { float x = a.getSample (0, i), y = hp2.processSample (hp.processSample (x)); eh += (double) y * y; et += (double) x * x; }
            printf ("stepping noise while a mod sweeps Fold: %.1f dB below the signal\n", 10 * std::log10 (et / (eh + 1e-30)));
            writeWav (a, "morph.wav");
        }
        // 4) mono tightness: back-to-back notes, how much of the previous note is still ringing 30 ms into the next
        {
            var s = deepCopy (base); setPath (s, { "amp", "r" }, 0.6);
            auto a = renderPatch (s, { { 0.05, 0.5, 36 }, { 0.5, 1.0, 43 } }, 1.4);
            var solo = deepCopy (s);
            auto b = renderPatch (solo, { { 0.5, 1.0, 43 } }, 1.4);
            double diff = 0, ref = 0;
            for (int i = (int) (0.53 * SR); i < (int) (0.7 * SR); ++i) { float d = a.getSample (0, i) - b.getSample (0, i); diff += (double) d * d; ref += (double) b.getSample (0, i) * b.getSample (0, i); }
            printf ("leftover from the previous note under a new mono note: %.1f dB below it\n", 10 * std::log10 (ref / (diff + 1e-30)));
        }
        // 5) volume linearity and loudness on a hot patch
        for (double vol : { 0.5, 0.7, 0.85, 1.0 })
        {
            var s = deepCopy (base);
            for (int i = 0; i < 3; ++i) { setPath (s, { "osc", i, "on" }, true); setPath (s, { "osc", i, "uni" }, 5); }
            setPath (s, { "master", "drive" }, 0.5); setPath (s, { "master", "vol" }, vol); setPath (s, { "master", "mono" }, false);
            auto a = renderPatch (s, { { 0.05, 1.3, 36 }, { 0.05, 1.3, 43 }, { 0.05, 1.3, 48 } }, 1.6);
            printf ("volume %3.0f%%: level %.1f dB, peak %.1f dBFS\n", vol * 100, rmsDb (a), peakDb (a));
        }
    }
    if (mode == "robust")
    {
        // reverb: does Decay really set the tail length, and how loud is the wet signal?
        for (double dec : { 0.5, 2.0, 6.0 })
        {
            var s = deepCopy (base); setPath (s, { "fx", "reverb", "on" }, true); setPath (s, { "fx", "reverb", "mix" }, 1.0); setPath (s, { "fx", "reverb", "decay" }, dec);
            setPath (s, { "amp", "r" }, 0.005);
            auto a = renderPatch (s, { { 0.05, 0.6, 48 } }, 0.7 + dec * 1.3);
            // level just after the note ends vs later: find time to fall 60 dB
            auto lvl = [&] (double t) { int i = (int) (t * SR); return Decibels::gainToDecibels (a.getRMSLevel (0, i, 1200) + 1e-9f); };
            double l0 = lvl (0.68), t60 = -1;
            for (double t = 0.7; t < 0.7 + dec * 1.3 - 0.05; t += 0.01) if (lvl (t) < l0 - 60) { t60 = t - 0.68; break; }
            printf ("reverb decay knob %.1f s -> measured tail %.2f s (start level %.1f dB, dry note %.1f dB)\n", dec, t60, l0, rmsDb (a, 0.2, 0.55));
        }
        // extreme settings, odd block sizes
        var x = deepCopy (base);
        for (int i = 0; i < 3; ++i) { setPath (x, { "osc", i, "on" }, true); setPath (x, { "osc", i, "uni" }, 7); setPath (x, { "osc", i, "warp", "fold" }, 1.0); setPath (x, { "osc", i, "warp", "crush" }, 0.7); }
        for (auto* k : { "phaser", "flanger", "chorus", "delay", "reverb" }) setPath (x, { "fx", k, "on" }, true);
        setPath (x, { "fx", "phaser", "fb" }, 1.0); setPath (x, { "fx", "phaser", "metal" }, 1.0); setPath (x, { "fx", "flanger", "fb" }, -1.0); setPath (x, { "fx", "delay", "fb" }, 0.95);
        setPath (x, { "fx", "delay", "mix" }, 1.0); setPath (x, { "fx", "reverb", "decay" }, 10.0); setPath (x, { "fx", "reverb", "mix" }, 1.0);
        setPath (x, { "filt", "res" }, 1.0); setPath (x, { "filt", "s24" }, true); setPath (x, { "filt", "cutoff" }, 400); setPath (x, { "filt", "lamt" }, 5.0); setPath (x, { "filt", "div" }, 8);
        setPath (x, { "master", "drive" }, 1.0); setPath (x, { "master", "vol" }, 1.0); setPath (x, { "master", "mono" }, false);
        setPath (x, { "routes" }, JSON::parse ("[{\"src\":0,\"path\":[\"osc\",0,\"pos\"],\"depth\":-1},{\"src\":1,\"path\":[\"filt\",\"cutoff\"],\"depth\":1},{\"src\":2,\"path\":[\"fx\",\"delay\",\"time\"],\"depth\":1},{\"src\":2,\"path\":[\"fx\",\"reverb\",\"decay\"],\"depth\":-1}]"));
        std::vector<Note> chord; for (int i = 0; i < 12; ++i) chord.push_back ({ 0.05 + i * 0.11, 2.0 + i * 0.05, 30 + i * 5 });
        for (int bs : { 1, 7, 37, 64, 480, 2048 })
        {
            double ms = 0; auto a = renderPatch (x, chord, 4.0, &ms, bs);
            bool bad = false; for (int c = 0; c < 2; ++c) for (int i = 0; i < a.getNumSamples(); ++i) if (! std::isfinite (a.getSample (c, i))) bad = true;
            printf ("worst-case patch, block %4d: peak %.2f dBFS, level %.1f dB, %s, %.0f%% of one core\n", bs, peakDb (a), rmsDb (a, 0.5, 3.5), bad ? "NON-FINITE" : "clean numbers", ms / 40.0);
            if (bs == 480) writeWav (a, "worst.wav");
        }
        // silence after everything stops (no stuck tails, no DC)
        {
            var s = deepCopy (base);
            auto a = renderPatch (s, { { 0.05, 0.5, 36 } }, 3.0);
            printf ("3 s after a note ends: level %.1f dB, DC %.6f\n", rmsDb (a, 2.5, 2.9), a.getSample (0, a.getNumSamples() - 1));
        }
    }
    if (mode == "bench" || mode == "audit")
    {
        var heavy = deepCopy (base);
        for (int i = 0; i < 3; ++i) { setPath (heavy, { "osc", i, "on" }, true); setPath (heavy, { "osc", i, "uni" }, 5); }
        for (auto* k : { "phaser", "flanger", "chorus", "delay", "reverb" }) setPath (heavy, { "fx", k, "on" }, true);
        setPath (heavy, { "filt", "lamt" }, 3.0); setPath (heavy, { "filt", "cutoff" }, 600);
        setPath (heavy, { "routes" }, JSON::parse ("[{\"src\":0,\"path\":[\"osc\",0,\"warp\",\"fold\"],\"depth\":0.6},{\"src\":1,\"path\":[\"osc\",1,\"pos\"],\"depth\":-0.8},{\"src\":2,\"path\":[\"master\",\"vol\"],\"depth\":-0.5}]"));
        double ms = 0; auto a = renderPatch (heavy, { { 0.05, 3.5, 36 } }, 4.0, &ms);
        printf ("\nheavy patch: 4 s of audio in %.0f ms = %.1f%% of one core; peak %.1f dBFS, level %.1f dB\n", ms, ms / 40.0, peakDb (a), rmsDb (a, 0.3, 3.0));
        writeWav (a, "heavy.wav");
        bool bad = false; for (int c = 0; c < 2; ++c) for (int i = 0; i < a.getNumSamples(); ++i) if (! std::isfinite (a.getSample (c, i))) bad = true;
        printf ("non-finite samples: %s\n", bad ? "YES" : "none");
    }
    return 0;
}

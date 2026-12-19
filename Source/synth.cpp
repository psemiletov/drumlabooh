/*
 * written at 2026 by Peter Semiletov with Gemini AI
 * this code is the public domain
 */

#include "synth.h"
#include <sstream>
#include <vector>
#include <cmath>
#include <map>
#include <algorithm>
#include <random>
#include <cstdlib>
#include <string>
#include <map>

#include <juce_audio_basics/juce_audio_basics.h>

#include "utl.h"

constexpr int kSineTableSize = 2048;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

float g_sine_table[kSineTableSize + 1];



void init_synth_wavetables()
{
    for (int i = 0; i <= kSineTableSize; ++i)
    {
        g_sine_table[i] = std::sin(static_cast<float>(i) * (kTwoPi / static_cast<float>(kSineTableSize)));
    }
}


inline float fast_sin (float phase)
{
    phase -= static_cast<int>(phase);

    if (phase < 0.0f)
        phase += 1.0f;

    float idx_f = phase * static_cast<float>(kSineTableSize);
    int idx = static_cast<int>(idx_f);
    float frac = idx_f - static_cast<float>(idx);

    return g_sine_table[idx] + frac * (g_sine_table[idx + 1] - g_sine_table[idx]);
}


void apply_buffer_fadeout(juce::AudioBuffer<float>* buffer, int samplerate, float fade_duration_sec = 0.003f)
{
    if (! buffer)
        return;

    int num_samples = buffer->getNumSamples();
    int fade_samples = static_cast<int>(samplerate * fade_duration_sec);

    if (fade_samples > num_samples / 2)
        fade_samples = num_samples / 2;

    if (fade_samples < 2)
        fade_samples = 2;

    float* data = buffer->getWritePointer(0);
    int start_fade_idx = num_samples - fade_samples;

    for (int i = 0; i < fade_samples; ++i)
    {
        float coeff = static_cast<float>(fade_samples - i) / static_cast<float>(fade_samples);
        data[start_fade_idx + i] *= coeff;
    }
}


std::map<std::string, float> parse_synth_params (const std::string& formula_str)
{
    std::map<std::string, float> params;

    size_t start = formula_str.find('(');
    size_t end   = formula_str.rfind(')');

    if (start == std::string::npos || end == std::string::npos || end <= start)
        return params;

    std::string inner = formula_str.substr(start + 1, end - start - 1);
    std::stringstream ss(inner);
    std::string item;

    while (std::getline(ss, item, ','))
    {
        item = trim(item);

        if (item.empty())
            continue;

        size_t eq = item.find('=');
        if (eq == std::string::npos)
            continue;

        std::string key = item.substr(0, eq);
        std::string val_str = item.substr(eq + 1);

        key = trim(key);
        val_str = trim(val_str);

        std::transform (key.begin(), key.end(), key.begin(),
                        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        try
        {
            float val = std::stof(val_str);
            params[key] = val;
        }
        catch (...)
        {
        }
    }

    return params;
}


inline float get_deterministic_noise (uint32_t& state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<float>(state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;
}


class Biquad
{
public:
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;

    void bandpass(float sr, float f0, float Q)
    {
        float w0 = 2.0f * kPi * f0 / sr;
        float cosw = std::cos(w0), sinw = std::sin(w0);
        float alpha = sinw / (2.0f * Q);
        float a0 = 1.0f + alpha;
        b0 =  alpha / a0;
        b1 =  0.0f;
        b2 = -alpha / a0;
        a1 = -2.0f * cosw / a0;
        a2 = (1.0f - alpha) / a0;
    }

    float process(float x)
    {
        float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};


juce::AudioBuffer<float>* render_boom (const std::string& formula_str, int samplerate)
{
    float duration   = 0.35f;
    float base_freq  = 70.0f;
    float freq_sweep = -40.0f;
    float noise_amt  = 0.3f;
    float roughness  = 0.6f;
    float wobble_rate = 24.0f;
    float attack = 0.001f;
    float release = 0.12f;
    float gain = 0.95f;
    float bubble_amt = 0.5f;

    float lpf_cutoff = 1400.0f;
    float hpf_cutoff = 45.0f;
    bool granular = true;
    float grain_mix = 0.4f;

    std::map<std::string, float> p = parse_synth_params(formula_str);

    if (p.count("duration"))  duration   = p["duration"];
    if (p.count("freq"))      base_freq  = p["freq"];
    if (p.count("sweep"))     freq_sweep = p["sweep"];
    if (p.count("noise"))     noise_amt  = p["noise"];
    if (p.count("roughness")) roughness  = p["roughness"];
    if (p.count("wobble"))    wobble_rate = p["wobble"];
    if (p.count("attack"))    attack     = p["attack"];
    if (p.count("release"))   release    = p["release"];
    if (p.count("gain"))      gain       = p["gain"];
    if (p.count("bubble"))    bubble_amt = p["bubble"];
    if (p.count("tone"))      lpf_cutoff = p["tone"];
    if (p.count("granular"))  granular   = (p["granular"] > 0.5f);
    if (p.count("grain_mix")) grain_mix  = p["grain_mix"];

    int num_samples = static_cast<int>(samplerate * (duration * 1.1f));
    if (num_samples < 100)
        num_samples = 100;

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    uint32_t noise_state = 13579;
    double phase1 = 0.0, phase2 = 0.0;
    float wobblePhase = 0.0f;
    float bubblePhase = 0.0f;

    float lpf_state = 0.0f;
    float hpf_prev_in = 0.0f;
    float hpf_prev_out = 0.0f;

    const float dt = 1.0f / static_cast<float>(samplerate);

    float rc_lpf = 1.0f / (kTwoPi * lpf_cutoff);
    float alpha_lpf = dt / (rc_lpf + dt);

    float rc_hpf = 1.0f / (kTwoPi * hpf_cutoff);
    float alpha_hpf = rc_hpf / (rc_hpf + dt);

    float micro_burst_env = 0.0f;
    float micro_burst_phase = 0.0f;
    int micro_burst_timer = 0;
    int next_burst_samples = static_cast<int>(samplerate * 0.02f);

    const float body_env_factor = std::exp(-dt / release);
    const float noise_env_factor = std::exp(-dt / (release * 0.5f));
    float body_env = 1.0f;
    float noise_env = 1.0f;

    const float wobble_phase_inc = kTwoPi * wobble_rate * dt;
    const float bubble_phase_inc = kTwoPi * 14.0f * dt;
    const float micro_burst_freq_inc = kTwoPi * (base_freq * 1.6f) * dt;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;
        float u = t / duration;

        if (t >= attack)
        {
            body_env *= body_env_factor;
            noise_env *= noise_env_factor;
        }
        else
        {
            body_env = t / attack;
            noise_env = t / attack;
        }

        float kick_drop = std::exp(-t * 70.0f);
        float freq1 = base_freq + (base_freq * 3.0f * kick_drop) + freq_sweep * u;
        float freq2 = base_freq * 0.5f + freq_sweep * 0.8f * u;

        float wobble = std::sin(wobblePhase) * roughness * 0.7f;
        wobblePhase += wobble_phase_inc;
        freq1 *= (1.0f + wobble);

        phase1 += static_cast<double>(kTwoPi) * freq1 * dt;
        phase2 += static_cast<double>(kTwoPi) * freq2 * dt;

        if (phase1 > kTwoPi)
            phase1 -= kTwoPi;

        if (phase2 > kTwoPi)
            phase2 -= kTwoPi;

        float tone_sig = std::sin(static_cast<float>(phase1)) * 0.75f + (std::sin(static_cast<float>(phase2 * 2.0f)) * 0.25f);

        float bubble = 1.0f + bubble_amt * std::sin(bubblePhase) * std::cos(bubblePhase * 0.4f);
        bubblePhase += bubble_phase_inc;

        if (bubblePhase > kTwoPi)
            bubblePhase -= kTwoPi;

        float raw_noise = get_deterministic_noise(noise_state);

        float granular_sig = 0.0f;
        if (granular)
        {
            micro_burst_timer++;

            if (micro_burst_timer >= next_burst_samples && u < 0.75f)
            {
                micro_burst_env = 1.0f;
                micro_burst_timer = 0;
                float jitter = get_deterministic_noise(noise_state);
                next_burst_samples = static_cast<int>(samplerate * (0.012f + std::abs(jitter) * 0.015f));
            }

            if (micro_burst_env > 0.001f)
            {
                micro_burst_phase += micro_burst_freq_inc;

                if (micro_burst_phase > kTwoPi)
                    micro_burst_phase -= kTwoPi;

                granular_sig = std::sin(micro_burst_phase) * micro_burst_env;
                micro_burst_env *= 0.993f;
            }
        }

        float click = 0.0f;

        if (t < 0.0025f)
            click = raw_noise * (1.0f - (t / 0.0025f)) * 0.85f;

        float body = (tone_sig * (1.0f - noise_amt) + (raw_noise * noise_env * noise_amt)) + click;

        if (granular)
            body = body * (1.0f - grain_mix) + (granular_sig * noise_env * grain_mix);

        body *= body_env * bubble * gain;

        lpf_state = lpf_state + alpha_lpf * (body - lpf_state);

        float hpf_out = alpha_hpf * (hpf_prev_out + lpf_state - hpf_prev_in);
        hpf_prev_in = lpf_state;
        hpf_prev_out = hpf_out;

        float s = std::tanh(hpf_out * 2.2f);
        data[i] = s;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}


juce::AudioBuffer<float>* render_gabber_kick(const std::string& formula_str, int samplerate)
{
    float f0 = 220.0f;
    float f1 = 42.0f;
    float decay = 0.38f;
    float drive = 0.8f;
    float tone = 500.0f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("f0"))    f0 = p["f0"];
    if (p.count("f1"))    f1 = p["f1"];
    if (p.count("decay")) decay = p["decay"];
    if (p.count("drive")) drive = p["drive"];
    if (p.count("tone"))  tone = p["tone"];

    int num_samples = static_cast<int>(samplerate * (decay * 1.1f));
    if (num_samples < 100) num_samples = 100;

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double phase = 0.0;

    float lpf_state = 0.0f;
    float dt = 1.0f / static_cast<float>(samplerate);
    float rc = 1.0f / (kTwoPi * tone);
    float alpha = dt / (rc + dt);

    const float env_factor = std::exp(-dt * (4.0f / decay));
    float env = 1.0f;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float freq = f1 + (f0 - f1) * std::exp(-t * 32.0f);
        phase += kTwoPi * freq * dt;

        float raw_sine = std::sin(phase);

        float gain = 1.0f + (drive * 12.0f) * std::exp(-t * 15.0f);
        float distorted = std::tanh(raw_sine * gain);

        lpf_state = lpf_state + alpha * (distorted - lpf_state);

        float mixed = (raw_sine * 0.3f) + (lpf_state * 0.7f);

        env *= env_factor;
        float sample = mixed * env;

        sample = std::tanh(sample * 1.1f);

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_computer_snare(const std::string& formula_str, int samplerate)
{
    float freq = 210.0f;
    float decay = 0.2f;
    float snap = 0.5f;
    float tone = 1200.0f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("freq"))  freq = p["freq"];
    if (p.count("decay")) decay = p["decay"];
    if (p.count("snap"))  snap = p["snap"];
    if (p.count("tone"))  tone = p["tone"];

    if (tone < 200.0f) tone = 200.0f;
    if (tone > samplerate * 0.45f) tone = samplerate * 0.45f;

    int num_samples = static_cast<int>(samplerate * (decay * 1.2f));
    if (num_samples < 100) num_samples = 100;

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);
    if (!buffer) return nullptr;
    float* data = buffer->getWritePointer(0);

    double phase1 = 0.0;
    double phase2 = 0.0;
    uint32_t noise_state = 0x12345678u;

    const float dt = 1.0f / static_cast<float>(samplerate);

    float f1 = freq;
    float f2 = freq * 1.48f;

    float noise_lpf_state = 0.0f;
    float noise_rc = 1.0f / (kTwoPi * 1200.0f);
    float noise_alpha = dt / (noise_rc + dt);

    float master_lpf_state = 0.0f;
    float master_rc = 1.0f / (kTwoPi * tone);
    float master_alpha = dt / (master_rc + dt);

    const float body_env_factor = std::exp(-dt * (4.5f / decay));
    float body_env = 1.0f;

    const float noise_env_factor = std::exp(-dt * (6.0f / decay));
    float noise_env = 1.0f;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float pitch_env = std::exp(-t * 35.0f);
        float current_f1 = f1 + (f1 * 0.5f) * pitch_env;
        float current_f2 = f2 + (f2 * 0.3f) * pitch_env;

        phase1 += kTwoPi * current_f1 * dt;
        if (phase1 > kTwoPi) phase1 -= kTwoPi;

        phase2 += kTwoPi * current_f2 * dt;
        if (phase2 > kTwoPi) phase2 -= kTwoPi;

        float body = (std::sin(phase1) + std::sin(phase2) * 0.6f) * 0.5f;
        body_env *= body_env_factor;
        body *= body_env;

        noise_state ^= noise_state << 13;
        noise_state ^= noise_state >> 17;
        noise_state ^= noise_state << 5;
        float raw_noise = static_cast<float>(noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

        noise_lpf_state = noise_lpf_state + noise_alpha * (raw_noise - noise_lpf_state);
        float snare_wires = raw_noise - noise_lpf_state;

        noise_env *= noise_env_factor;
        float wire_envelope = noise_env * (1.0f - std::exp(-t * 800.0f));
        snare_wires *= wire_envelope * snap * 1.8f;

        float raw_sample = body * 0.7f + snare_wires;

        master_lpf_state = master_lpf_state + master_alpha * (raw_sample - master_lpf_state);
        float sample = master_lpf_state;

        sample = std::tanh(sample * 1.5f);

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_computer_tom(const std::string& formula_str, int samplerate)
{
    float base_freq = 150.0f;
    float decay = 0.35f;
    float click_mix = 0.2f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("freq"))  base_freq = p["freq"];
    if (p.count("decay")) decay = p["decay"];
    if (p.count("click")) click_mix = p["click"];

    int num_samples = static_cast<int>(samplerate * (decay * 1.1f));
    if (num_samples < 100) num_samples = 100;

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double phase = 0.0;
    double click_phase = 0.0;

    float dt = 1.0f / static_cast<float>(samplerate);
    float env_factor = std::exp(-dt * (4.0f / decay));
    float env = 1.0f;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float freq = base_freq + base_freq * 1.5f * std::exp(-t * 30.0f);
        phase += 2.0 * kPi * freq * dt;

        env *= env_factor;
        float sample = std::sin(phase) * env;

        if (t < 0.008f)
        {
            click_phase += 2.0 * kPi * (base_freq * 3.0f) * dt;
            float square_click = (std::sin(click_phase) >= 0.0f) ? 1.0f : -1.0f;
            float click_env = (1.0f - t / 0.008f);
            sample += square_click * click_mix * click_env;
        }

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_coldwave_snare(const std::string& formula_str, int samplerate)
{
    float f0 = 210.0f;
    float f1 = 115.0f;
    float decay = 0.17f;
    float crunch = 0.5f;
    float tone = 900.0f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("f0"))     f0 = p["f0"];
    if (p.count("f1"))     f1 = p["f1"];
    if (p.count("decay"))  decay = p["decay"];
    if (p.count("crunch")) crunch = p["crunch"];
    if (p.count("tone"))   tone = p["tone"];

    int num_samples = static_cast<int>(samplerate * (decay * 1.2f));
    if (num_samples < 100) num_samples = 100;

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double phase = 0.0;
    uint32_t cw_noise_state = 43210;

    float lpf_state = 0.0f;
    float dt = 1.0f / static_cast<float>(samplerate);
    float rc = 1.0f / (kTwoPi * tone);
    float alpha = dt / (rc + dt);

    float body_env_factor = std::exp(-dt * (6.0f / decay));
    float body_env = 1.0f;

    float noise_env_factor = std::exp(-dt * (8.0f / decay));
    float noise_env = 1.0f;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;
        float sample = 0.0f;

        if (t < decay)
        {
            float freq = f1 + (f0 - f1) * std::exp(-t * 40.0f);
            phase += 2.0 * kPi * freq * dt;
            body_env *= body_env_factor;
            sample += std::sin(phase) * body_env * 0.5f;
        }

        cw_noise_state ^= cw_noise_state << 13;
        cw_noise_state ^= cw_noise_state >> 17;
        cw_noise_state ^= cw_noise_state << 5;
        float raw_noise = static_cast<float>(cw_noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

        lpf_state = lpf_state + alpha * (raw_noise - lpf_state);

        noise_env *= noise_env_factor;
        float current_n_env = noise_env;
        if (t < 0.002f) current_n_env *= (t / 0.002f);

        sample += lpf_state * current_n_env * crunch;

        sample = std::tanh(sample * 1.2f);

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_psytrance_kick(const std::string& formula_str, int samplerate)
{
    float f0 = 240.0f;
    float f1 = 38.0f;
    float decay = 0.22f;
    float click_level = 0.35f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("f0"))     f0 = p["f0"];
    if (p.count("f1"))     f1 = p["f1"];
    if (p.count("decay"))  decay = p["decay"];
    if (p.count("click"))  click_level = p["click"];

    int num_samples = static_cast<int>(samplerate * (decay * 1.1f));
    if (num_samples < 100) num_samples = 100;

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double phase = 0.0;
    uint32_t click_noise_state = 9999;

    float dt = 1.0f / static_cast<float>(samplerate);
    float env_factor = std::exp(-dt * (4.0f / decay));
    float env = 1.0f;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float freq = f1 + (f0 - f1) * std::exp(-t * 35.0f);
        phase += 2.0 * kPi * freq * dt;

        env *= env_factor;
        float sample = std::sin(phase) * env;

        if (t < 0.004f)
        {
            click_noise_state ^= click_noise_state << 13;
            click_noise_state ^= click_noise_state >> 17;
            click_noise_state ^= click_noise_state << 5;
            float noise_click = static_cast<float>(click_noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

            float click_env = (1.0f - t / 0.004f);
            sample += noise_click * click_level * click_env;
        }

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_hihat(const std::string& formula_str, int samplerate)
{
    float decay = 0.08f;
    float tone = 7000.0f;
    float hpf_freq = 4500.0f;
    float q = 0.707f;
    float noise_mix = 0.5f;
    float metal_mix = 0.5f;
    float pitch = 1.0f;
    float detune = 0.0f;
    float drive = 1.0f;

    bool is_open = (formula_str.rfind("hihat_open(", 0) == 0);
    if (is_open)
    {
        decay = 0.35f;
    }

    auto params = parse_synth_params(formula_str);
    if (params.count("decay"))  decay = params["decay"];
    if (params.count("tone"))   tone = params["tone"];
    if (params.count("hpf"))    hpf_freq = params["hpf"];
    if (params.count("q"))      q = params["q"];
    if (params.count("res"))    q = params["res"];
    if (params.count("noise"))  noise_mix = params["noise"];
    if (params.count("metal"))  metal_mix = params["metal"];
    if (params.count("pitch"))  pitch = params["pitch"];
    if (params.count("detune")) detune = params["detune"];
    if (params.count("drive"))  drive = params["drive"];

    int num_samples = static_cast<int>(samplerate * (decay * 1.2f));
    if (num_samples < 100) num_samples = 100;

    auto* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    uint32_t noise_state = 54321;

    float base_metal_freqs[6] = { 405.3f, 535.1f, 723.4f, 845.2f, 1150.0f, 1420.0f };
    double metal_phases[6] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };

    float phase_incs[6];
    for (int m = 0; m < 6; ++m)
    {
        float freq_mod = base_metal_freqs[m] * (1.0f + static_cast<float>(m) * detune * 0.15f);
        phase_incs[m] = (freq_mod * pitch) * (1.0f / static_cast<float>(samplerate));
    }

    float dt = 1.0f / static_cast<float>(samplerate);

    if (hpf_freq < 100.0f) hpf_freq = 100.0f;
    if (hpf_freq > samplerate * 0.45f) hpf_freq = samplerate * 0.45f;
    if (q < 0.5f) q = 0.5f;
    if (q > 10.0f) q = 10.0f;

    float f = 2.0f * std::sin(static_cast<float>(kPi) * hpf_freq * dt);
    float damp = 1.0f / q;
    float hp_s1 = 0.0f;
    float hp_s2 = 0.0f;

    float rc_lpf = 1.0f / (2.0f * kPi * tone);
    float alpha_lpf = rc_lpf / (rc_lpf + dt);
    float lpf_prev = 0.0f;

    float env_factor = std::exp(-dt * (3.0f / decay));
    float env = 1.0f;

    const float inv_attack_time = 1.0f / 0.002f;
    const bool apply_drive = (drive > 1.0f);

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float metal_sample = 0.0f;
        for (int m = 0; m < 6; ++m)
        {
            metal_phases[m] += phase_incs[m];
            if (metal_phases[m] >= 1.0) metal_phases[m] -= 1.0;

            float sig = fast_sin(static_cast<float>(metal_phases[m]));
            metal_sample += (sig >= 0.0f ? 1.0f : -1.0f);
        }
        metal_sample /= 6.0f;

        float noise_sample = get_deterministic_noise(noise_state);
        float raw_mix = (metal_sample * metal_mix) + (noise_sample * noise_mix);

        float hp_out = raw_mix - hp_s2 - damp * hp_s1;
        float bp_out = f * hp_out + hp_s1;
        float lp_out = f * bp_out + hp_s2;

        hp_s1 = bp_out;
        hp_s2 = lp_out;

        if (std::isnan(hp_out) || std::isinf(hp_out))
            hp_out = 0.0f;

        lpf_prev = alpha_lpf * lpf_prev + (1.0f - alpha_lpf) * hp_out;

        env *= env_factor;
        float current_env = env;
        if (t < 0.002f)
        {
            current_env *= (t * inv_attack_time);
        }

        float sample = lpf_prev * current_env;

        if (apply_drive)
        {
            sample = std::tanh(sample * drive);
        }

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_clap(const std::string& formula_str, int session_samplerate)
{
    float decay = 0.28f;
    float tone = 1400.0f;
    float spread = 0.011f;
    int burst_count = 4;
    float drive = 1.5f;

    auto params = parse_synth_params(formula_str);
    if (params.count("decay"))  decay = params["decay"];
    if (params.count("tone"))   tone = params["tone"];
    if (params.count("spread")) spread = params["spread"];
    if (params.count("count"))  burst_count = static_cast<int>(params["count"]);
    if (params.count("drive"))  drive = params["drive"];

    if (decay < 0.05f) decay = 0.05f;
    if (decay > 2.0f) decay = 2.0f;
    if (burst_count < 1) burst_count = 1;
    if (burst_count > 12) burst_count = 12;

    int num_samples = static_cast<int>(session_samplerate * (decay * 1.2f));
    if (num_samples < 200) num_samples = 200;

    auto* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    uint32_t noise_state = 77777;
    const float dt = 1.0f / static_cast<float>(session_samplerate);

    float lpf_state1 = 0.0f;
    float lpf_state2 = 0.0f;

    const float rc = 1.0f / (2.0f * 3.14159265f * tone);
    const float alpha = dt / (rc + dt);

    const float tail_env_factor = std::exp(-dt * (3.0f / decay));
    float tail_env = 1.0f;

    const float burst_decay_factor = std::exp(-dt * 450.0f);

    float burst_times[12];
    float burst_accents[12];
    float b_env[12] = { 0.0f };
    bool b_active[12] = { false };

    for (int b = 0; b < burst_count; ++b)
    {
        burst_times[b] = static_cast<float>(b) * spread;
        burst_accents[b] = (b == 0) ? 1.6f : (1.0f - 0.05f * static_cast<float>(b));
    }

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        noise_state ^= noise_state << 13;
        noise_state ^= noise_state >> 17;
        noise_state ^= noise_state << 5;
        float noise = static_cast<float>(noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

        float burst_env = 0.0f;
        for (int b = 0; b < burst_count; ++b)
        {
            if (!b_active[b] && t >= burst_times[b])
            {
                b_active[b] = true;
                float dt_burst = t - burst_times[b];
                b_env[b] = std::exp(-dt_burst * 450.0f) * burst_accents[b];
            }
            else if (b_active[b])
            {
                b_env[b] *= burst_decay_factor;
            }
            burst_env += b_env[b];
        }

        float current_tail_env = tail_env;
        tail_env *= tail_env_factor;

        float total_env = (burst_env * 0.85f) + (current_tail_env * 0.15f);

        lpf_state1 += alpha * (noise - lpf_state1);
        lpf_state2 += alpha * (lpf_state1 - lpf_state2);

        float clap_body = (lpf_state1 * 0.5f + lpf_state2 * 1.5f);
        float sample = clap_body * total_env;

        sample = std::tanh(sample * drive);

        if (!std::isfinite(sample)) sample = 0.0f;
        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, session_samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_fart(const std::string& formula_str, int session_samplerate)
{
    float decay = 0.45f;
    float tone = 650.0f;
    float spread = 0.022f;
    int burst_count = 8;
    float pitch = 45.0f;
    float wet = 1.2f;

    auto params = parse_synth_params(formula_str);
    if (params.count("decay"))  decay = params["decay"];
    if (params.count("tone"))   tone = params["tone"];
    if (params.count("spread")) spread = params["spread"];
    if (params.count("count"))  burst_count = static_cast<int>(params["count"]);
    if (params.count("pitch"))  pitch = params["pitch"];
    if (params.count("freq"))   pitch = params["freq"];
    if (params.count("wet"))    wet = params["wet"];

    if (burst_count < 1) burst_count = 1;
    if (tone < 80.0f) tone = 80.0f;

    int num_samples = static_cast<int>(session_samplerate * (decay * 1.2f));
    if (num_samples < 200) num_samples = 200;

    auto* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    uint32_t noise_state = 77777;
    float lpf_state = 0.0f;
    float dt = 1.0f / static_cast<float>(session_samplerate);

    float rc = 1.0f / (2.0f * 3.14159265f * tone);
    float alpha = dt / (rc + dt);

    double phase = 0.0;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float burst_env = 0.0f;
        for (int b = 0; b < burst_count; ++b)
        {
            float burst_time = static_cast<float>(b) * spread;
            if (t >= burst_time)
            {
                float dt_burst = t - burst_time;
                burst_env += std::exp(-dt_burst * 120.0f);
            }
        }

        float main_env = std::exp(-t * (3.0f / decay));

        float noise = get_deterministic_noise(noise_state);
        lpf_state = lpf_state + alpha * (noise - lpf_state);

        float current_pitch = pitch + pitch * 0.5f * std::exp(-t * 25.0f);
        phase += 2.0 * 3.14159265 * current_pitch * dt;
        float sub_osc = std::sin(phase) * main_env;

        float combined_signal = (lpf_state * burst_env * 0.7f) + (sub_osc * 0.4f);

        float sample = combined_signal * main_env;
        if (wet > 0.1f)
        {
            sample = std::tanh(sample * (1.0f + wet));
        }

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, session_samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_snare(const std::string& formula_str, int samplerate)
{
    float f0 = 200.0f;
    float f1 = 110.0f;
    float decay = 0.18f;
    float noise_level = 0.6f;
    float noise_decay = 0.12f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("f0"))      f0 = p["f0"];
    if (p.count("f1"))      f1 = p["f1"];
    if (p.count("decay"))   decay = p["decay"];
    if (p.count("noise"))   noise_level = p["noise"];
    if (p.count("n_decay")) noise_decay = p["n_decay"];

    int num_samples = static_cast<int>(samplerate * std::max(decay, noise_decay) * 1.1f);
    if (num_samples <= 0)
        num_samples = static_cast<int>(samplerate * 0.25f);

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double phase = 0.0;
    uint32_t snare_noise_state = 12345;
    float lpf_state = 0.0f;
    float dt = 1.0f / static_cast<float>(samplerate);

    float rc = 1.0f / (2.0f * 3.14159265f * 2500.0f);
    float alpha = dt / (rc + dt);

    float body_env_factor = std::exp(-dt * (6.0f / decay));
    float body_env = 1.0f;

    float noise_env_factor = std::exp(-dt * (8.0f / noise_decay));
    float noise_env = 1.0f;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;
        float sample = 0.0f;

        if (t < decay)
        {
            float freq = f1 + (f0 - f1) * std::exp(-t * 45.0f);
            phase += 2.0 * kPi * freq * dt;

            body_env *= body_env_factor;
            sample += std::sin(phase) * body_env * 0.45f;
        }

        if (t < noise_decay)
        {
            snare_noise_state ^= snare_noise_state << 13;
            snare_noise_state ^= snare_noise_state >> 17;
            snare_noise_state ^= snare_noise_state << 5;
            float raw_noise = static_cast<float>(snare_noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

            lpf_state = lpf_state + alpha * (raw_noise - lpf_state);

            noise_env *= noise_env_factor;
            float current_n_env = noise_env;
            if (t < 0.0015f) current_n_env *= (t / 0.0015f);

            sample += lpf_state * current_n_env * noise_level;
        }

        data[i] = std::tanh(sample * 1.3f);
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_kick(const std::string& formula_str, int samplerate)
{
    float f0 = 150.0f;
    float f1 = 45.0f;
    float decay = 0.35f;
    float click_level = 0.2f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("f0"))    f0 = p["f0"];
    if (p.count("f1"))    f1 = p["f1"];
    if (p.count("decay")) decay = p["decay"];
    if (p.count("click")) click_level = p["click"];

    int num_samples = static_cast<int>(samplerate * decay);
    if (num_samples <= 0)
        num_samples = static_cast<int>(samplerate * 0.5f);

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double phase = 0.0;
    uint32_t noise_state = 0x13579BDFu;

    const float dt = 1.0f / static_cast<float>(samplerate);
    const double TWO_PI_DT = kTwoPi * dt;
    const float env_decay_coeff = 3.0f / decay;
    const float inv_click_duration = 1.0f / 0.005f;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float freq = f1 + (f0 - f1) * std::exp(-t * 20.0f);
        phase += TWO_PI_DT * freq;
        if (phase > kTwoPi) phase -= kTwoPi;

        float env = std::exp(-t * env_decay_coeff);
        float sample = std::sin(phase) * env;

        if (t < 0.005f)
        {
            noise_state ^= noise_state << 13;
            noise_state ^= noise_state >> 17;
            noise_state ^= noise_state << 5;
            float raw_noise = static_cast<float>(noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;
            float click = raw_noise * (1.0f - t * inv_click_duration);
            sample += click * click_level;
        }

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_kick2(const std::string& formula_str, int samplerate)
{
    float f0 = 150.0f;
    float f1 = 45.0f;
    float decay = 0.35f;
    float click_level = 0.2f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("f0"))    f0 = p["f0"];
    if (p.count("f1"))    f1 = p["f1"];
    if (p.count("decay")) decay = p["decay"];
    if (p.count("click")) click_level = p["click"];

    int num_samples = static_cast<int>(samplerate * decay);
    if (num_samples <= 0)
        num_samples = static_cast<int>(samplerate * 0.5f);

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double phase = 0.0;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) / samplerate;

        float freq = f1 + (f0 - f1) * std::exp(-t * 20.0f);
        phase += 2.0 * kPi * freq / samplerate;

        float env = std::exp(-t * (3.0f / decay));
        float sample = std::sin(phase) * env;

        if (t < 0.005f)
        {
            float click = (static_cast<float>(rand()) / RAND_MAX * 2.0f - 1.0f) * (1.0f - t / 0.005f);
            sample += click * click_level;
        }

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_box_sound(const std::string& formula_str, int samplerate)
{
    float duration   = 0.32f;
    float base_freq  = 55.0f;
    float freq_sweep = -25.0f;
    float noise_mix  = 0.7f;
    float bass_mix   = 0.4f;
    float vibrato_r  = 22.0f;
    float vibrato_d  = 0.5f;
    float squeak_mix = 0.25f;
    float attack     = 0.002f;
    float release    = 0.14f;
    float gain       = 0.95f;

    float cutoff_min = 120.0f;
    float cutoff_max = 900.0f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("duration")) duration   = p["duration"];
    if (p.count("freq"))     base_freq  = p["freq"];
    if (p.count("sweep"))    freq_sweep = p["sweep"];
    if (p.count("noise"))    noise_mix  = p["noise"];
    if (p.count("bass"))     bass_mix   = p["bass"];
    if (p.count("vibrato")) vibrato_r  = p["vibrato"];
    if (p.count("squeak"))   squeak_mix = p["squeak"];
    if (p.count("attack"))   attack     = p["attack"];
    if (p.count("release"))  release    = p["release"];
    if (p.count("gain"))     gain       = p["gain"];

    int num_samples = static_cast<int>(samplerate * (duration * 1.1f));
    if (num_samples < 100) num_samples = 100;

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    uint32_t noise_state = 98765;
    double bass_phase = 0.0;
    double squeak_phase = 0.0;
    float vibrato_phase = 0.0f;

    float brown_noise = 0.0f;

    float lpf_state = 0.0f;
    float hpf_prev_in = 0.0f;
    float hpf_prev_out = 0.0f;

    float dt = 1.0f / static_cast<float>(samplerate);
    float hpf_cutoff = 35.0f;
    float rc_hpf = 1.0f / (2.0f * kPi * hpf_cutoff);
    float alpha_hpf = rc_hpf / (rc_hpf + dt);

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;
        float u = t / duration;

        float env = (t < attack)
        ? (t / attack)
        : std::exp(-(t - attack) / release);

        float pressure_env = env * (1.0f + 1.5f * std::exp(-t * 25.0f));

        float vibrato = std::sin(vibrato_phase) * vibrato_d;
        vibrato_phase += kTwoPi * vibrato_r * dt;

        float current_freq = base_freq + freq_sweep * u;
        current_freq *= (1.0f + vibrato);

        bass_phase += kTwoPi * current_freq * dt;
        float bass_wave = std::sin(bass_phase);
        bass_wave += std::sin(bass_phase * 2.0f) * 0.4f;

        float white = get_deterministic_noise(noise_state);
        brown_noise = brown_noise * 0.92f + white * 0.28f;

        float squeak = 0.0f;
        if (u < 0.4f)
        {
            float squeak_freq = 1800.0f + 600.0f * std::sin(u * 15.0f);
            squeak_phase += kTwoPi * squeak_freq * dt;
            squeak = std::sin(squeak_phase) * (white * 0.5f + 0.5f) * (1.0f - u / 0.4f) * squeak_mix;
        }

        float dynamic_cutoff = cutoff_min + (cutoff_max - cutoff_min) * pressure_env;
        float rc_lpf = 1.0f / (2.0f * kPi * dynamic_cutoff);
        float alpha_lpf = dt / (rc_lpf + dt);

        float mixed = (brown_noise * noise_mix) + (bass_wave * bass_mix * 0.5f) + squeak;
        mixed *= pressure_env;

        lpf_state = lpf_state + alpha_lpf * (mixed - lpf_state);

        float hpf_out = alpha_hpf * (hpf_prev_out + lpf_state - hpf_prev_in);
        hpf_prev_in = lpf_state;
        hpf_prev_out = hpf_out;

        float s = std::tanh(hpf_out * 2.5f) * gain;
        data[i] = s;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_cowbell_sound2(const std::string& formula_str, int samplerate)
{
    float base_freq = 560.0f;
    float ratio     = 1.45f;
    float decay     = 0.18f;
    float tone      = 1200.0f;
    float drive     = 1.2f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("freq"))  base_freq = p["freq"];
    if (p.count("ratio")) ratio     = p["ratio"];
    if (p.count("decay")) decay     = p["decay"];
    if (p.count("tone"))  tone      = p["tone"];
    if (p.count("drive")) drive     = p["drive"];

    int num_samples = static_cast<int>(samplerate * (decay * 1.2f));
    if (num_samples < 100) num_samples = 100;

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);

    if (!buffer)
    {
        std::cerr << "[ERROR] Failed to allocate audio buffer for cowbell!\n";
        return nullptr;
    }

    float* data = buffer->getWritePointer(0);

    double phase1 = 0.0;
    double phase2 = 0.0;

    const float dt = 1.0f / static_cast<float>(samplerate);

    const double inc1 = kTwoPi * base_freq * dt;
    const double inc2 = kTwoPi * (base_freq * ratio) * dt;

    float lpf_state = 0.0f;
    float rc = 1.0f / (2.0f * static_cast<float>(kPi) * tone);
    float alpha = dt / (rc + dt);

    const float env_factor = std::exp(-dt * (4.0f / decay));
    float env = 1.0f;

    const float inv_click_time = 1.0f / 0.0015f;
    const bool apply_drive = (drive > 1.0f);

    float t = 0.0f;

    for (int i = 0; i < num_samples; ++i, t += dt)
    {
        phase1 += inc1;
        if (phase1 > kTwoPi) phase1 -= kTwoPi;

        phase2 += inc2;
        if (phase2 > kTwoPi) phase2 -= kTwoPi;

        float sq1 = (std::sin(static_cast<float>(phase1)) >= 0.0f) ? 1.0f : -1.0f;
        float sq2 = (std::sin(static_cast<float>(phase2)) >= 0.0f) ? 1.0f : -1.0f;

        float raw_signal = (sq1 * 0.5f) + (sq2 * 0.5f);

        lpf_state += alpha * (raw_signal - lpf_state);

        float current_env = env;
        env *= env_factor;

        float click = 0.0f;
        if (t < 0.0015f)
            click = (1.0f - t * inv_click_time) * 0.4f;

        float sample = (lpf_state + click) * current_env;

        if (apply_drive)
            sample = std::tanh(sample * drive);

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_cowbell_sound(const std::string& formula_str, int samplerate)
{
    float base_freq = 560.0f;
    float ratio     = 1.45f;
    float decay     = 0.18f;
    float tone      = 1200.0f;
    float drive     = 1.2f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("freq"))  base_freq = p["freq"];
    if (p.count("ratio")) ratio     = p["ratio"];
    if (p.count("decay")) decay     = p["decay"];
    if (p.count("tone"))  tone      = p["tone"];
    if (p.count("drive")) drive     = p["drive"];

    int num_samples = static_cast<int>(samplerate * (decay * 1.2f));
    if (num_samples < 100) num_samples = 100;

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);

    if (!buffer)
    {
        std::cerr << "[ERROR] Failed to allocate audio buffer for cowbell!\n";
        return nullptr;
    }

    float* data = buffer->getWritePointer(0);

    double phase1 = 0.0;
    double phase2 = 0.0;

    float dt = 1.0f / static_cast<float>(samplerate);

    float lpf_state = 0.0f;
    float rc = 1.0f / (kTwoPi * tone);
    float alpha = dt / (rc + dt);

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float freq1 = base_freq;
        float freq2 = base_freq * ratio;

        phase1 += kTwoPi * freq1 * dt;
        phase2 += kTwoPi * freq2 * dt;

        float sq1 = (std::sin(phase1) >= 0.0f) ? 1.0f : -1.0f;
        float sq2 = (std::sin(phase2) >= 0.0f) ? 1.0f : -1.0f;

        float raw_signal = (sq1 * 0.5f) + (sq2 * 0.5f);

        lpf_state = lpf_state + alpha * (raw_signal - lpf_state);

        float env = std::exp(-t * (4.0f / decay));

        float click = 0.0f;
        if (t < 0.0015f)
            click = (1.0f - t / 0.0015f) * 0.4f;

        float sample = (lpf_state + click) * env;

        if (drive > 1.0f)
            sample = std::tanh(sample * drive);

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_rimshot(const std::string& formula_str, int samplerate)
{
    float freq  = 440.0f;
    float decay = 0.12f;
    float click = 0.7f;
    float tone  = 2500.0f;
    float drive = 1.4f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("freq"))  freq = p["freq"];
    if (p.count("decay")) decay = p["decay"];
    if (p.count("click")) click = p["click"];
    if (p.count("tone"))  tone = p["tone"];
    if (p.count("drive")) drive = p["drive"];

    int num_samples = static_cast<int>(samplerate * (decay * 1.2f));
    if (num_samples < 100) num_samples = 100;

    auto* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double phase = 0.0;
    uint32_t rim_noise_state = 54321;
    float lpf_state = 0.0f;
    float dt = 1.0f / static_cast<float>(samplerate);

    float rc = 1.0f / (2.0f * kPi * tone);
    float alpha = dt / (rc + dt);

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float current_freq = freq + freq * 0.8f * std::exp(-t * 80.0f);
        phase += 2.0 * kPi * current_freq * dt;
        float body_env = std::exp(-t * (5.0f / decay));
        float body = std::sin(phase) * body_env * 0.4f;

        rim_noise_state ^= rim_noise_state << 13;
        rim_noise_state ^= rim_noise_state >> 17;
        rim_noise_state ^= rim_noise_state << 5;
        float raw_noise = static_cast<float>(rim_noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

        lpf_state = lpf_state + alpha * (raw_noise - lpf_state);

        float click_env = 0.0f;
        if (t < 0.003f)
            click_env = (1.0f - t / 0.003f);
        else
            click_env = std::exp(-t * 30.0f) * 0.15f;

        float rim_click = lpf_state * click_env * click;

        float sample = body + rim_click;

        if (drive > 1.0f)
            sample = std::tanh(sample * drive);

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_dnb_kick(const std::string& formula_str, int samplerate)
{
    float start_freq = 150.0f;
    float end_freq   = 45.0f;
    float pitch_time = 0.035f;
    float decay      = 0.35f;
    float click      = 1.5f;
    float drive      = 2.0f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("start_freq")) start_freq = p["start_freq"];
    if (p.count("end_freq"))   end_freq   = p["end_freq"];
    if (p.count("pitch_time")) pitch_time = p["pitch_time"];
    if (p.count("decay"))      decay      = p["decay"];
    if (p.count("click"))      click      = p["click"];
    if (p.count("drive"))      drive      = p["drive"];

    int num_samples = static_cast<int>(samplerate * (decay * 1.2f));
    if (num_samples < 100) num_samples = 100;

    auto* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double phase = 0.0;
    float dt = 1.0f / static_cast<float>(samplerate);
    uint32_t noise_state = 13579;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float freq = end_freq + (start_freq - end_freq) * std::exp(-t / pitch_time);
        phase += 2.0 * kPi * freq * dt;

        float env = std::exp(-t * (3.0f / decay));
        float sub = std::sin(phase) * env;

        noise_state ^= noise_state << 13;
        noise_state ^= noise_state >> 17;
        noise_state ^= noise_state << 5;
        float noise = static_cast<float>(noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

        float click_env = 0.0f;
        if (t < 0.004f)
            click_env = (1.0f - t / 0.004f) * click;

        float trans = noise * click_env;

        float sample = sub + trans;

        sample = std::tanh(sample * drive);

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.005f);
    return buffer;
}

juce::AudioBuffer<float>* render_dnb_snare(const std::string& formula_str, int samplerate)
{
    float body_freq = 210.0f;
    float decay     = 0.25f;
    float snap      = 2.0f;
    float tone      = 3500.0f;
    float drive     = 1.8f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("body_freq")) body_freq = p["body_freq"];
    if (p.count("decay"))     decay     = p["decay"];
    if (p.count("snap"))      snap      = p["snap"];
    if (p.count("tone"))      tone      = p["tone"];
    if (p.count("drive"))     drive     = p["drive"];

    int num_samples = static_cast<int>(samplerate * (decay * 1.2f));
    if (num_samples < 100) num_samples = 100;

    auto* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double phase = 0.0;
    uint32_t noise_state = 98765;
    float lpf_state = 0.0f;
    float dt = 1.0f / static_cast<float>(samplerate);

    float rc = 1.0f / (2.0f * kPi * tone);
    float alpha = dt / (rc + dt);

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float cur_freq = body_freq + body_freq * 0.5f * std::exp(-t * 50.0f);
        phase += 2.0 * kPi * cur_freq * dt;
        float body_env = std::exp(-t * (6.0f / decay));
        float body = std::sin(phase) * body_env * 0.6f;

        noise_state ^= noise_state << 13;
        noise_state ^= noise_state >> 17;
        noise_state ^= noise_state << 5;
        float raw_noise = static_cast<float>(noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

        lpf_state = lpf_state + alpha * (raw_noise - lpf_state);

        float wire_env = std::exp(-t * (4.0f / decay)) * snap;
        if (t < 0.002f)
            wire_env *= 2.5f;

        float wires = lpf_state * wire_env * 0.5f;

        float sample = body + wires;

        sample = std::tanh(sample * drive);

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.004f);
    return buffer;
}

juce::AudioBuffer<float>* render_snare_fluffy(const std::string& formula_str, int samplerate)
{
    float body_freq  = 190.0f;
    float decay      = 0.22f;
    float snap       = 2.2f;
    float fm_amount  = 1.5f;
    float tone       = 4200.0f;
    float drive      = 2.0f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("freq"))      body_freq = p["freq"];
    if (p.count("body_freq")) body_freq = p["body_freq"];
    if (p.count("decay"))     decay     = p["decay"];
    if (p.count("snap"))      snap      = p["snap"];
    if (p.count("fm"))        fm_amount = p["fm"];
    if (p.count("tone"))      tone      = p["tone"];
    if (p.count("drive"))     drive     = p["drive"];

    int num_samples = static_cast<int>(samplerate * (decay * 1.2f));
    if (num_samples < 100) num_samples = 100;

    auto* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double phase1 = 0.0, phase2 = 0.0, fm_phase = 0.0;
    uint32_t noise_state = 0xACE1u;
    float lpf_state = 0.0f;
    float dt = 1.0f / static_cast<float>(samplerate);

    float rc = 1.0f / (2.0f * kPi * tone);
    float alpha = dt / (rc + dt);

    const int delay_len = static_cast<int>(samplerate * 0.002f);
    std::vector<float> noise_delay(delay_len > 0 ? delay_len : 1, 0.0f);
    int delay_idx = 0;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float pitch_env = std::exp(-t * 60.0f);
        float cur_freq = body_freq + (body_freq * 0.7f * pitch_env);

        float fm_env = std::exp(-t * 250.0f) * fm_amount;
        fm_phase += 2.0 * kPi * (cur_freq * 2.25f) * dt;
        float fm_mod = std::sin(fm_phase) * fm_env;

        phase1 += 2.0 * kPi * cur_freq * dt + fm_mod;
        phase2 += 2.0 * kPi * (cur_freq * 1.6f) * dt;

        float body_env = std::exp(-t * (5.5f / decay));
        float body = (std::sin(phase1) * 0.6f + std::sin(phase2) * 0.3f) * body_env;

        noise_state ^= noise_state << 13;
        noise_state ^= noise_state >> 17;
        noise_state ^= noise_state << 5;
        float raw_noise = static_cast<float>(noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

        lpf_state = lpf_state + alpha * (raw_noise - lpf_state);

        float delayed_noise = noise_delay[delay_idx];
        noise_delay[delay_idx] = lpf_state;
        delay_idx = (delay_idx + 1) % noise_delay.size();

        float dense_noise = lpf_state + (delayed_noise * 0.4f);

        float snap_env = std::exp(-t * (4.2f / decay)) * snap;
        if (t < 0.003f)
            snap_env *= 2.2f;

        float wires = dense_noise * snap_env * 0.45f;

        float sample = body + wires;
        if (drive > 1.0f)
            sample = std::tanh(sample * drive);

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.004f);
    return buffer;
}

juce::AudioBuffer<float>* render_metal(const std::string& formula_str, int samplerate)
{
    float decay = 1.2f;
    float metal = 750.0f;
    float tone = 5500.0f;
    float drive = 1.3f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("decay")) decay = p["decay"];
    if (p.count("metal")) metal = p["metal"];
    if (p.count("tone"))  tone  = p["tone"];
    if (p.count("drive")) drive = p["drive"];

    int num_samples = static_cast<int>(samplerate * decay);
    if (num_samples < 100) num_samples = 100;

    auto* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double p1 = 0.0, p2 = 0.0, p3 = 0.0, p4 = 0.0, p5 = 0.0, p6 = 0.0;
    uint32_t noise_state = 0x98765432u;

    float dt = 1.0f / static_cast<float>(samplerate);

    float bpf_s1 = 0.0f, bpf_s2 = 0.0f;
    float w0 = 2.0f * kPi * tone * dt;
    if (w0 > 0.8f) w0 = 0.8f;
    float q = 2.0f;
    float alpha = w0 / q;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        p1 += 2.0 * kPi * (metal * 1.000f) * dt;
        p2 += 2.0 * kPi * (metal * 1.473f) * dt;
        p3 += 2.0 * kPi * (metal * 2.154f) * dt;
        p4 += 2.0 * kPi * (metal * 3.112f) * dt;
        p5 += 2.0 * kPi * (metal * 4.391f) * dt;
        p6 += 2.0 * kPi * (metal * 5.817f) * dt;

        float osc1 = (std::sin(p1) > 0.0f ? 1.0f : -1.0f);
        float osc2 = (std::sin(p2) > 0.0f ? 1.0f : -1.0f);
        float osc3 = std::sin(p3);
        float osc4 = std::sin(p4);
        float osc5 = std::sin(p5);
        float osc6 = std::sin(p6);

        float metallic_ring = (osc1 * osc3 + osc2 * osc4 + osc5 * osc6) * 0.33f;

        noise_state ^= noise_state << 13;
        noise_state ^= noise_state >> 17;
        noise_state ^= noise_state << 5;
        float raw_noise = static_cast<float>(noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

        float combined = (raw_noise * 0.35f) + (metallic_ring * 0.65f);

        bpf_s1 = bpf_s1 + w0 * (combined - bpf_s1 - alpha * bpf_s2);
        bpf_s2 = bpf_s2 + w0 * bpf_s1;
        float filtered = bpf_s1;

        float body_env = std::exp(-t * (4.5f / decay));
        float noise_env = std::exp(-t * (6.0f / decay));

        float attack = 0.0f;
        if (t < 0.002f)
            attack = (1.0f - t / 0.002f) * 1.5f;

        float sample = (filtered * noise_env + metallic_ring * body_env * 0.5f + attack) * body_env;

        float release_fade = 1.0f;
        float tail_time = decay * 0.2f;
        if (t > (decay - tail_time))
        {
            release_fade = (decay - t) / tail_time;
            if (release_fade < 0.0f) release_fade = 0.0f;
        }

        sample *= release_fade;

        if (drive > 1.0f)
            sample = std::tanh(sample * drive);

        data[i] = sample;
    }

    return buffer;
}

juce::AudioBuffer<float>* render_crash(const std::string& formula_str, int samplerate)
{
    float size = 18.0f;
    float decay = 0.0f;
    float tone = 5500.0f;
    float noise_mix = 0.6f;
    float metal_mix = 0.4f;
    float pitch = 1.0f;
    float detune = 0.35f;
    float drive = 1.2f;

    auto params = parse_synth_params(formula_str);
    if (params.count("size"))   size = params["size"];
    if (params.count("decay"))  decay = params["decay"];
    if (params.count("tone"))   tone = params["tone"];
    if (params.count("noise"))  noise_mix = params["noise"];
    if (params.count("metal"))  metal_mix = params["metal"];
    if (params.count("pitch"))  pitch = params["pitch"];
    if (params.count("detune")) detune = params["detune"];
    if (params.count("drive"))  drive = params["drive"];

    if (size < 12.0f) size = 12.0f;
    if (size > 24.0f) size = 24.0f;

    float size_scale = 16.0f / size;
    pitch *= size_scale;

    tone *= (1.0f - (size - 14.0f) * 0.03f);

    if (decay <= 0.0f)
        decay = 1.2f + (size - 14.0f) * 0.18f;

    int num_samples = static_cast<int>(samplerate * (decay * 1.1f));
    if (num_samples < 100) num_samples = 100;

    auto* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    uint32_t noise_state = 0xABCD1234u;

    float base_metal_freqs[6] = { 280.5f, 410.2f, 595.8f, 780.4f, 1050.0f, 1380.0f };
    float metal_phases[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };

    float hpf_prev_input = 0.0f;
    float hpf_prev_output = 0.0f;

    float dt = 1.0f / static_cast<float>(samplerate);
    float rc = 1.0f / (2.0f * kPi * tone);
    float alpha = rc / (rc + dt);

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float metal_sample = 0.0f;
        for (int m = 0; m < 6; ++m)
        {
            float freq_mod = base_metal_freqs[m] * (1.0f + static_cast<float>(m) * detune * 0.2f);
            metal_phases[m] += (freq_mod * pitch) * dt;
            if (metal_phases[m] >= 1.0f) metal_phases[m] -= 1.0f;
            float sq = (metal_phases[m] < 0.5f) ? 1.0f : -1.0f;
            metal_sample += sq;
        }
        metal_sample /= 6.0f;

        noise_state ^= noise_state << 13;
        noise_state ^= noise_state >> 17;
        noise_state ^= noise_state << 5;
        float noise_sample = static_cast<float>(noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

        float raw_mix = (metal_sample * metal_mix) + (noise_sample * noise_mix);

        float hpf_output = alpha * (hpf_prev_output + raw_mix - hpf_prev_input);
        hpf_prev_input = raw_mix;
        hpf_prev_output = hpf_output;

        float env = std::exp(-2.5f * (t / decay));
        if (t < 0.003f)
            env *= (t / 0.003f) * 2.5f;

        float sample = hpf_output * env;

        if (drive > 1.0f)
            sample = std::tanh(sample * drive);

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.015f);
    return buffer;
}

struct Mode
{
    float coef1 = 0.0f, coef2 = 0.0f;
    float y1 = 0.0f, y2 = 0.0f;
    float amp = 0.0f;
};

juce::AudioBuffer<float>* render_crash_hybrid(const std::string& formula_str, int samplerate)
{
    if (samplerate <= 0) samplerate = 44100;

    float decay = 1.5f;
    float tone = 5500.0f;
    float pitch = 1.0f;
    float drive = 1.2f;
    float noise_mix = 0.5f;

    auto params = parse_synth_params(formula_str);

    if (params.count("decay"))  decay = params["decay"];
    if (params.count("tone"))   tone = params["tone"];
    if (params.count("pitch"))  pitch = params["pitch"];
    if (params.count("drive"))  drive = params["drive"];
    if (params.count("noise"))  noise_mix = params["noise"];

    if (decay < 0.1f) decay = 0.1f;
    if (decay > 6.0f) decay = 6.0f;

    if (pitch < 0.3f) pitch = 0.3f;
    if (pitch > 3.0f) pitch = 3.0f;

    if (noise_mix < 0.0f) noise_mix = 0.0f;
    if (noise_mix > 1.0f) noise_mix = 1.0f;

    float cutoff = tone;

    if (cutoff <= 1.0f)
        cutoff = 2000.0f + cutoff * 8000.0f;

    if (cutoff < 500.0f) cutoff = 500.0f;
    if (cutoff > samplerate * 0.45f) cutoff = samplerate * 0.45f;

    int num_samples = static_cast<int>(samplerate * (decay * 1.1f));
    if (num_samples < 512) num_samples = 512;

    auto* buffer = new juce::AudioBuffer<float>(1, num_samples);
    if (!buffer) return nullptr;
    float* data = buffer->getWritePointer(0);

    uint32_t noise_state = 0xABCD1234u;
    uint32_t strike_noise_state = 0x55AA3311u;

    float base_freqs[6] = { 205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f };
    float phases[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };

    float strike_freqs[4] = { 3800.0f, 5100.0f, 6600.0f, 8400.0f };
    float strike_phases[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

    float dt = 1.0f / static_cast<float>(samplerate);

    float hpf_prev_input = 0.0f;
    float hpf_prev_output = 0.0f;

    float rc = 1.0f / (2.0f * kPi * cutoff);
    float alpha = rc / (rc + dt);

    float noise_lpf_state = 0.0f;
    float noise_alpha = dt / (0.00003f + dt);

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float metal_sample = 0.0f;
        for (int m = 0; m < 6; ++m)
        {
            phases[m] += (base_freqs[m] * pitch) * dt;
            if (phases[m] >= 1.0f) phases[m] -= 1.0f;

            metal_sample += (phases[m] < 0.5f) ? 1.0f : -1.0f;
        }
        metal_sample /= 6.0f;

        float strike_sample = 0.0f;
        float pitch_drop = 1.0f + 3.0f * std::exp(-t * 3000.0f);

        for (int s = 0; s < 4; ++s)
        {
            strike_phases[s] += (strike_freqs[s] * pitch * pitch_drop) * dt;
            if (strike_phases[s] >= 1.0f) strike_phases[s] -= 1.0f;

            strike_sample += std::sin(strike_phases[s] * 2.0f * kPi);
        }
        strike_sample *= 0.25f;

        float strike_env = std::exp(-t * 900.0f);

        strike_noise_state ^= strike_noise_state << 13;
        strike_noise_state ^= strike_noise_state >> 17;
        strike_noise_state ^= strike_noise_state << 5;
        float stick_click = static_cast<float>(strike_noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;
        stick_click *= std::exp(-t * 1800.0f);

        noise_state ^= noise_state << 13;
        noise_state ^= noise_state >> 17;
        noise_state ^= noise_state << 5;
        float raw_noise = static_cast<float>(noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

        noise_lpf_state += noise_alpha * (raw_noise - noise_lpf_state);
        float noise_diff = raw_noise - noise_lpf_state;

        float noise_sample = (noise_lpf_state * 0.4f + noise_diff * 1.2f);

        float raw_mix = (metal_sample * (1.0f - noise_mix))
        + (noise_sample * noise_mix)
        + (strike_sample * strike_env * 1.2f)
        + (stick_click * 0.6f);

        float hpf_output = alpha * (hpf_prev_output + raw_mix - hpf_prev_input);
        hpf_prev_input = raw_mix;
        hpf_prev_output = hpf_output;

        float env = std::exp(-3.5f * std::pow(t / decay, 0.85f));
        if (t < 0.0008f)
            env *= (t / 0.0008f);

        float sample = hpf_output * env;

        if (drive > 1.0f)
            sample = std::tanh(sample * drive);

        if (!std::isfinite(sample)) sample = 0.0f;

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.02f);
    return buffer;
}

juce::AudioBuffer<float>* render_ride(const std::string& formula_str, int samplerate)
{
    float decay = 1.8f;
    float pitch = 1.1f;
    float tone = 0.6f;
    float drive = 1.1f;
    float noise = 0.25f;
    float ping = 0.6f;

    std::map<std::string, float> p = parse_synth_params(formula_str);

    if (p.count("decay")) decay = p["decay"];
    if (p.count("pitch")) pitch = p["pitch"];
    if (p.count("tone"))  tone  = p["tone"];
    if (p.count("drive")) drive = p["drive"];
    if (p.count("noise")) noise = p["noise"];
    if (p.count("ping"))  ping  = p["ping"];

    if (decay < 0.1f) decay = 0.1f;
    if (decay > 8.0f) decay = 8.0f;

    float filter_freq = tone;
    if (filter_freq <= 1.0f)
        filter_freq = 4000.0f + filter_freq * 10000.0f;

    if (filter_freq < 1000.0f) filter_freq = 1000.0f;
    if (filter_freq > samplerate * 0.45f) filter_freq = samplerate * 0.45f;

    int num_samples = static_cast<int>(samplerate * decay);

    if (num_samples < 100) num_samples = 100;

    auto* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double p1 = 0.0, p2 = 0.0, p3 = 0.0, p4 = 0.0, p5 = 0.0, p6 = 0.0;
    uint32_t noise_state = 0x87654321u;
    uint32_t ping_noise_state = 0x12345678u;

    float dt = 1.0f / static_cast<float>(samplerate);

    float bpf_s1 = 0.0f, bpf_s2 = 0.0f;
    float w0 = kTwoPi * filter_freq * dt;
    if (w0 > 0.92f) w0 = 0.92f;

    float q = 1.4f;
    float alpha = w0 / q;

    float base_metal = 1250.0f * pitch;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        p1 += kTwoPi * (base_metal * 1.000f) * dt;
        p2 += kTwoPi * (base_metal * 1.618f) * dt;
        p3 += kTwoPi * (base_metal * 2.542f) * dt;
        p4 += kTwoPi * (base_metal * 3.833f) * dt;
        p5 += kTwoPi * (base_metal * 5.211f) * dt;
        p6 += kTwoPi * (base_metal * 7.145f) * dt;

        float osc1 = std::sin(p1);
        float osc2 = std::sin(p2);
        float osc3 = std::sin(p3);
        float osc4 = std::sin(p4);
        float osc5 = std::sin(p5);
        float osc6 = std::sin(p6);

        float metallic_ring = (osc1 * osc3 + osc2 * osc4 + osc5 * osc6) * 0.22f;

        noise_state ^= noise_state << 13;
        noise_state ^= noise_state >> 17;
        noise_state ^= noise_state << 5;
        float raw_noise = static_cast<float>(noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

        ping_noise_state ^= ping_noise_state << 13;
        ping_noise_state ^= ping_noise_state >> 17;
        ping_noise_state ^= ping_noise_state << 5;
        float raw_ping_noise = static_cast<float>(ping_noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

        float stick_ping_env = std::exp(-t * 400.0f) * ping;
        float stick_ping = raw_ping_noise * stick_ping_env;

        float combined = (raw_noise * noise) + (metallic_ring * (1.0f - noise)) + (stick_ping * 1.5f);

        bpf_s1 = bpf_s1 + w0 * (combined - bpf_s1 - alpha * bpf_s2);
        bpf_s2 = bpf_s2 + w0 * bpf_s1;
        float filtered = bpf_s1;

        float body_env = std::exp(-t * (4.5f / decay));

        float sample = (filtered * body_env * 0.55f + metallic_ring * body_env * 0.25f);

        float release_fade = 1.0f;
        float tail_time = decay * 0.2f;

        if (t > (decay - tail_time))
        {
            release_fade = (decay - t) / tail_time;
            if (release_fade < 0.0f) release_fade = 0.0f;
        }

        sample *= release_fade;

        if (drive > 1.0f)
            sample = std::tanh(sample * drive);

        data[i] = sample;
    }

    return buffer;
}

juce::AudioBuffer<float>* render_glass(const std::string& formula_str, int samplerate)
{
    float decay = 1.8f;
    float pitch = 1.1f;
    float tone = 0.6f;
    float drive = 1.1f;
    float noise = 0.25f;
    float ping = 0.6f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("decay")) decay = p["decay"];
    if (p.count("pitch")) pitch = p["pitch"];
    if (p.count("tone"))  tone  = p["tone"];
    if (p.count("drive")) drive = p["drive"];
    if (p.count("noise")) noise = p["noise"];
    if (p.count("ping"))  ping  = p["ping"];

    if (decay < 0.1f) decay = 0.1f;
    if (decay > 8.0f) decay = 8.0f;

    float filter_freq = tone;
    if (filter_freq <= 1.0f)
        filter_freq = 3000.0f + filter_freq * 9000.0f;

    if (filter_freq < 500.0f) filter_freq = 500.0f;
    if (filter_freq > samplerate * 0.45f) filter_freq = samplerate * 0.45f;

    int num_samples = static_cast<int>(samplerate * decay);
    if (num_samples < 100) num_samples = 100;

    auto* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double p1 = 0.0, p2 = 0.0, p3 = 0.0, p4 = 0.0, p5 = 0.0, p6 = 0.0;
    uint32_t noise_state = 0x87654321u;

    float dt = 1.0f / static_cast<float>(samplerate);

    float bpf_s1 = 0.0f, bpf_s2 = 0.0f;
    float w0 = 2.0f * kPi * filter_freq * dt;
    if (w0 > 0.9f) w0 = 0.9f;
    float q = 1.8f;
    float alpha = w0 / q;

    float base_glass = 1200.0f * pitch;

    float body_env_factor = std::exp(-dt * (5.0f / decay));
    float body_env = 1.0f;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        p1 += (base_glass * 1.000f) * dt;
        p2 += (base_glass * 1.618f) * dt;
        p3 += (base_glass * 2.542f) * dt;
        p4 += (base_glass * 3.833f) * dt;
        p5 += (base_glass * 5.211f) * dt;
        p6 += (base_glass * 7.145f) * dt;

        float osc1 = fast_sin(static_cast<float>(p1));
        float osc2 = fast_sin(static_cast<float>(p2));
        float osc3 = fast_sin(static_cast<float>(p3));
        float osc4 = fast_sin(static_cast<float>(p4));
        float osc5 = fast_sin(static_cast<float>(p5));
        float osc6 = fast_sin(static_cast<float>(p6));

        float glass_ring = (osc1 * osc3 + osc2 * osc4 + osc5 * osc6) * 0.25f;

        noise_state ^= noise_state << 13;
        noise_state ^= noise_state >> 17;
        noise_state ^= noise_state << 5;
        float raw_noise = static_cast<float>(noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

        float combined = (raw_noise * noise) + (glass_ring * (1.0f - noise));

        bpf_s1 = bpf_s1 + w0 * (combined - bpf_s1 - alpha * bpf_s2);
        bpf_s2 = bpf_s2 + w0 * bpf_s1;
        float filtered = bpf_s1;

        body_env *= body_env_factor;

        float attack = 0.0f;
        if (t < 0.0012f)
            attack = (1.0f - t / 0.0012f) * 3.5f * ping;

        float sample = (filtered * body_env * 0.5f + glass_ring * body_env * 0.3f + attack);

        float release_fade = 1.0f;
        float tail_time = decay * 0.25f;
        if (t > (decay - tail_time))
        {
            release_fade = (decay - t) / tail_time;
            if (release_fade < 0.0f) release_fade = 0.0f;
        }

        sample *= release_fade;

        if (drive > 1.0f)
            sample = std::tanh(sample * drive);

        data[i] = sample;
    }

    return buffer;
}

juce::AudioBuffer<float>* render_psykick(const std::string& formula_str, int samplerate)
{
    float f0 = 240.0f;
    float f1 = 38.0f;
    float decay = 0.22f;
    float click_level = 0.25f;
    float drive = 0.5f;
    float curve = 35.0f;
    float fm = 0.3f;
    float click_hp = 3000.0f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("f0"))       f0 = p["f0"];
    if (p.count("f1"))       f1 = p["f1"];
    if (p.count("decay"))    decay = p["decay"];
    if (p.count("click"))    click_level = p["click"];
    if (p.count("drive"))    drive = p["drive"];
    if (p.count("curve"))    curve = p["curve"];
    if (p.count("fm"))       fm = p["fm"];
    if (p.count("click_hp")) click_hp = p["click_hp"];

    int num_samples = static_cast<int>(samplerate * (decay * 1.1f));
    if (num_samples < 100) num_samples = 100;

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double phase = 0.0;
    uint32_t click_noise_state = 9999;

    float dt = 1.0f / static_cast<float>(samplerate);
    float env_factor = std::exp(-dt * (4.0f / decay));
    float env = 1.0f;

    float hp_alpha = 1.0f / (1.0f + kTwoPi * click_hp * dt);
    float prev_noise_in = 0.0f;
    float prev_noise_out = 0.0f;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float freq_env = std::exp(-t * curve);
        float freq = f1 + (f0 - f1) * freq_env;

        float fm_mod = std::sin(2.0 * kPi * freq * 2.0 * t) * fm * freq_env * 50.0f;
        phase += kTwoPi * (freq + fm_mod) * dt;

        env *= env_factor;
        float body_signal = std::sin(phase) * env;

        if (drive > 0.001f)
        {
            float pre_gain = 1.0f + drive * 6.0f;
            float raw_driven = body_signal * pre_gain;
            float clipped = std::max(-1.0f, std::min(1.0f, raw_driven));
            body_signal = juce::jmap(drive, 0.0f, 1.0f, body_signal, clipped * 0.9f);
        }

        float sample = body_signal;

        if (t < 0.004f)
        {
            click_noise_state ^= click_noise_state << 13;
            click_noise_state ^= click_noise_state >> 17;
            click_noise_state ^= click_noise_state << 5;
            float raw_noise = static_cast<float>(click_noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

            float filtered_noise = hp_alpha * (prev_noise_out + raw_noise - prev_noise_in);
            prev_noise_in = raw_noise;
            prev_noise_out = filtered_noise;

            float click_env = (1.0f - t / 0.004f);
            sample += filtered_noise * click_level * click_env;
        }

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_goakick(const std::string& formula_str, int samplerate)
{
    float f0 = 220.0f;
    float f1 = 48.0f;
    float decay = 0.28f;
    float punch = 0.40f;
    float warmth = 0.35f;
    float bit_depth = 16.0f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("f0"))        f0 = p["f0"];
    if (p.count("f1"))        f1 = p["f1"];
    if (p.count("decay"))     decay = p["decay"];
    if (p.count("punch"))     punch = p["punch"];
    if (p.count("warmth"))    warmth = p["warmth"];
    if (p.count("bit_depth")) bit_depth = p["bit_depth"];

    int num_samples = static_cast<int>(samplerate * (decay * 1.1f));
    if (num_samples < 100) num_samples = 100;

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double phase_body = 0.0;
    double phase_punch = 0.0;

    const float dt = 1.0f / static_cast<float>(samplerate);

    float env_factor = std::exp(-dt * (3.5f / decay));
    float env = 1.0f;

    float pitch_env_factor = std::exp(-dt * 28.0f);
    float pitch_env = 1.0f;

    const float steps = std::pow(2.0f, bit_depth - 1.0f);
    const bool apply_bitcrush = (bit_depth < 15.9f);
    const bool apply_warmth = (warmth > 0.05f);
    const float warmth_drive = 1.0f + warmth * 1.8f;
    const float warmth_offset = 0.05f * warmth;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float freq_body = f1 + (f0 - f1) * pitch_env;
        pitch_env *= pitch_env_factor;

        phase_body += kTwoPi * freq_body * dt;
        if (phase_body > kTwoPi) phase_body -= kTwoPi;

        env *= env_factor;
        float sin_wave = std::sin(static_cast<float>(phase_body));

        float phase_norm = static_cast<float>(phase_body / kPi);
        float tri_wave = 0.0f;
        if (phase_norm < 1.0f)
            tri_wave = -1.0f + 2.0f * phase_norm;
        else
            tri_wave = 3.0f - 2.0f * phase_norm;

        float body_signal = juce::jmap(warmth, 0.0f, 1.0f, sin_wave, tri_wave) * env;

        float punch_signal = 0.0f;
        if (t < 0.015f)
        {
            float p_env = (1.0f - t / 0.015f);
            float freq_punch = 160.0f * p_env;
            phase_punch += kTwoPi * freq_punch * dt;
            if (phase_punch > kTwoPi) phase_punch -= kTwoPi;
            punch_signal = std::sin(static_cast<float>(phase_punch)) * p_env * punch;
        }

        float sample = body_signal + punch_signal;

        if (apply_warmth)
        {
            sample += warmth_offset;
            sample = std::tanh(sample * warmth_drive);
        }

        if (apply_bitcrush)
            sample = std::round(sample * steps) / steps;

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}

juce::AudioBuffer<float>* render_goasnare(const std::string& formula_str, int samplerate)
{
    float tone_freq = 180.0f;
    float tone_decay = 0.08f;
    float noise_freq = 3200.0f;
    float noise_decay = 0.16f;
    float snappy = 0.50f;
    float drive = 0.35f;
    float bit_depth = 16.0f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("tone_freq"))   tone_freq = p["tone_freq"];
    if (p.count("tone_decay"))  tone_decay = p["tone_decay"];
    if (p.count("noise_freq"))  noise_freq = p["noise_freq"];
    if (p.count("noise_decay")) noise_decay = p["noise_decay"];
    if (p.count("snappy"))      snappy = p["snappy"];
    if (p.count("drive"))       drive = p["drive"];
    if (p.count("bit_depth"))   bit_depth = p["bit_depth"];

    float max_decay = std::max(tone_decay, noise_decay);
    int num_samples = static_cast<int>(samplerate * (max_decay * 1.2f));
    if (num_samples < 100) num_samples = 100;

    juce::AudioBuffer<float>* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double phase1 = 0.0;
    double phase2 = 0.0;
    uint32_t noise_state = 54321;

    const float dt = 1.0f / static_cast<float>(samplerate);

    float tone_env_factor = std::exp(-dt * (4.5f / tone_decay));
    float noise_env_factor = std::exp(-dt * (4.0f / noise_decay));
    float pitch_env_factor = std::exp(-dt * 40.0f);

    float env_tone = 1.0f;
    float env_noise = 1.0f;
    float pitch_env = 1.0f;

    float w0 = static_cast<float>(kTwoPi) * noise_freq * dt;
    float q = 1.8f;
    float alpha = std::sin(w0) / (2.0f * q);
    float b0 = alpha;
    float b2 = -alpha;
    float a0 = 1.0f + alpha;
    float a1 = -2.0f * std::cos(w0);
    float a2 = 1.0f - alpha;

    float x1 = 0.0f, x2 = 0.0f, y1 = 0.0f, y2 = 0.0f;

    const float steps = std::pow(2.0f, bit_depth - 1.0f);
    const bool apply_bitcrush = (bit_depth < 15.9f);
    const bool apply_drive = (drive > 0.01f);
    const float drive_mult = 1.0f + drive * 2.5f;

    const float tone_mix = 1.0f - snappy * 0.7f;
    const float noise_mix = snappy * 1.3f;

    for (int i = 0; i < num_samples; ++i)
    {
        float t = static_cast<float>(i) * dt;

        float f1 = tone_freq + 60.0f * pitch_env;
        float f2 = tone_freq * 1.55f + 80.0f * pitch_env;
        pitch_env *= pitch_env_factor;

        phase1 += kTwoPi * f1 * dt;
        phase2 += kTwoPi * f2 * dt;
        if (phase1 > kTwoPi) phase1 -= kTwoPi;
        if (phase2 > kTwoPi) phase2 -= kTwoPi;

        env_tone *= tone_env_factor;
        float tone_signal = (std::sin(static_cast<float>(phase1)) * 0.6f +
        std::sin(static_cast<float>(phase2)) * 0.4f) * env_tone;

        noise_state ^= noise_state << 13;
        noise_state ^= noise_state >> 17;
        noise_state ^= noise_state << 5;
        float raw_noise = static_cast<float>(noise_state & 0x7FFFFFFF) / 1073741824.0f - 1.0f;

        float filtered_noise = (b0 / a0) * raw_noise + (b2 / a0) * x2 - (a1 / a0) * y1 - (a2 / a0) * y2;
        x2 = x1; x1 = raw_noise;
        y2 = y1; y1 = filtered_noise;

        env_noise *= noise_env_factor;
        float noise_signal = filtered_noise * env_noise;

        float sample = tone_signal * tone_mix + noise_signal * noise_mix;

        if (apply_drive)
            sample = std::tanh(sample * drive_mult);

        if (apply_bitcrush)
            sample = std::round(sample * steps) / steps;

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.003f);
    return buffer;
}


juce::AudioBuffer<float>* render_indian_modal(const std::string& formula_str, int samplerate)
{
    if (samplerate <= 0)
        samplerate = 48000;

    float base_freq    = 70.0f;
    float glide_semis  = 4.0f;
    float glide_decay  = 0.14f;
    float decay        = 0.42f;
    float spread       = 1.00f;
    float q            = 14.0f;
    float click_amt    = 0.65f;
    float noise_amt    = 0.35f;
    float drive        = 1.35f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("freq"))        base_freq   = p["freq"];
    if (p.count("glide"))       glide_semis = p["glide"];
    if (p.count("glide_decay")) glide_decay = p["glide_decay"];
    if (p.count("decay"))       decay       = p["decay"];
    if (p.count("spread"))      spread      = p["spread"];
    if (p.count("q"))           q           = p["q"];
    if (p.count("click"))       click_amt   = p["click"];
    if (p.count("noise"))       noise_amt   = p["noise"];
    if (p.count("drive"))       drive       = p["drive"];

    base_freq   = std::clamp(base_freq, 25.0f, 1200.0f);
    decay       = std::clamp(decay, 0.03f, 3.0f);
    glide_decay = std::clamp(glide_decay, 0.005f, 2.0f);
    q           = std::clamp(q, 2.0f, 60.0f);

    const float total_time = std::max(decay, glide_decay);
    int num_samples = static_cast<int>(samplerate * (total_time * 1.15f));
    if (num_samples < 128)
        num_samples = 128;

    auto* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    // Cytomic TPT SVF для каждой моды
    struct TptSvf {
        float ic1eq = 0.0f;
        float ic2eq = 0.0f;

        float processBandpass(float v0, float g, float k) {
            const float a1 = 1.0f / (1.0f + g * (g + k));
            const float a2 = g * a1;
            const float a3 = g * a2;

            const float v3 = v0 - ic2eq;
            const float v1 = a1 * ic1eq + a2 * v3;
            const float v2 = ic2eq + a2 * ic1eq + a3 * v3;

            ic1eq = 2.0f * v1 - ic1eq;
            ic2eq = 2.0f * v2 - ic2eq;
            return v1; // Нормированный полосовой выход (gain = 1 на f0)
        }
    };

    constexpr int kModes = 6;
    // Спектр мембраны со сьяхи (почти гармонический, с лёгкой негармоничностью)
    const float base_ratios[kModes]  = { 1.00f, 1.98f, 2.95f, 3.91f, 4.94f, 6.08f };
    const float mode_weights[kModes] = { 1.35f, 0.72f, 0.45f, 0.28f, 0.16f, 0.09f };
    const float decay_scales[kModes] = { 1.00f, 0.55f, 0.34f, 0.22f, 0.14f, 0.09f };

    float ratios[kModes];
    float mode_env[kModes];
    float mode_decay_factor[kModes];
    float mode_q[kModes];
    TptSvf filters[kModes];

    const float sr = static_cast<float>(samplerate);
    const float dt = 1.0f / sr;
    const float glide_decay_factor = std::exp(-dt / glide_decay);
    float glide_env = 1.0f;

    for (int m = 0; m < kModes; ++m)
    {
        ratios[m] = (m == 0) ? 1.0f : (1.0f + (base_ratios[m] - 1.0f) * spread);
        mode_env[m] = 1.0f;

        const float m_decay = std::max(0.012f, decay * decay_scales[m]);
        mode_decay_factor[m] = std::exp(-dt / m_decay);

        // Согласуем добротность резонатора со временем затухания моды,
        // чтобы резонанс естественно звенел весь заданный decay
        const float f_nom = base_freq * ratios[m];
        const float target_q = kPi * f_nom * (m_decay * 0.65f);
        mode_q[m] = std::clamp(std::max(q * (m == 0 ? 1.2f : 0.85f), target_q), 3.0f, 95.0f);
    }

    uint32_t noise_state = 0x13579BDFu;
    const int click_samples = std::max(1, static_cast<int>(sr * 0.0020f));
    const int noise_samples = std::max(1, static_cast<int>(sr * 0.0140f));

    // Однополюсный LPF для возбудителя (смягчает щелчок на низких басовых пресетах)
    const float exc_cutoff = std::clamp(base_freq * 14.0f, 600.0f, 5500.0f);
    const float exc_rc = 1.0f / (kTwoPi * exc_cutoff);
    const float exc_alpha = dt / (exc_rc + dt);
    float exc_lpf = 0.0f;

    const float max_freq = sr * 0.45f;

    for (int i = 0; i < num_samples; ++i)
    {
        float raw_exciter = 0.0f;
        if (i < click_samples)
        {
            // Полусинусный импульс удара пальца/основания ладони
            const float phase = static_cast<float>(i) / static_cast<float>(click_samples);
            raw_exciter += std::sin(phase * kPi) * click_amt * 2.2f;
        }
        if (i < noise_samples)
        {
            const float n_env = std::pow(1.0f - static_cast<float>(i) / static_cast<float>(noise_samples), 1.5f);
            raw_exciter += get_deterministic_noise(noise_state) * noise_amt * n_env * 1.4f;
        }

        exc_lpf += exc_alpha * (raw_exciter - exc_lpf);

        // Глиссандо питча с лёгким начальным провалом/подъёмом (характерно для бая)
        const float pitch_mult = std::pow(2.0f, (glide_semis * glide_env) / 12.0f);
        glide_env *= glide_decay_factor;

        float sum = 0.0f;
        for (int m = 0; m < kModes; ++m)
        {
            const float f0 = std::clamp(base_freq * ratios[m] * pitch_mult, 20.0f, max_freq);
            const float g = std::tan(kPi * f0 * dt);
            const float k = 1.0f / mode_q[m];

            const float mode_out = filters[m].processBandpass(exc_lpf, g, k);
            sum += mode_out * mode_weights[m] * mode_env[m];
            mode_env[m] *= mode_decay_factor[m];
        }

        float sample = std::tanh(sum * drive);
        if (!std::isfinite(sample))
            sample = 0.0f;

        data[i] = sample;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.004f);
    return buffer;
}

juce::AudioBuffer<float>* render_indian_fm(const std::string& formula_str, int samplerate)
{
    if (samplerate <= 0)
        samplerate = 48000;

    float carrier_freq = 77.0f;
    float mod_ratio    = 2.00f;
    float fm_start     = 3.2f;
    float fm_end       = 0.18f;
    float fm_decay     = 0.020f;
    float pitch_semis  = 3.8f;
    float pitch_decay  = 0.130f;
    float decay        = 0.375f;
    float sub_mix      = 0.40f;
    float drive        = 1.18f;

    std::map<std::string, float> p = parse_synth_params(formula_str);
    if (p.count("freq"))        carrier_freq = p["freq"];
    if (p.count("ratio"))       mod_ratio    = p["ratio"];
    if (p.count("fm_start"))    fm_start     = p["fm_start"];
    if (p.count("fm_end"))      fm_end       = p["fm_end"];
    if (p.count("fm_decay"))    fm_decay     = p["fm_decay"];
    if (p.count("glide"))       pitch_semis  = p["glide"];
    if (p.count("glide_decay")) pitch_decay  = p["glide_decay"];
    if (p.count("decay"))       decay        = p["decay"];
    if (p.count("sub"))         sub_mix      = p["sub"];
    if (p.count("drive"))       drive        = p["drive"];

    if (carrier_freq < 20.0f) carrier_freq = 20.0f;
    if (decay < 0.02f)        decay = 0.02f;
    if (pitch_decay < 0.005f) pitch_decay = 0.005f;
    if (fm_decay < 0.002f)    fm_decay = 0.002f;
    sub_mix = std::clamp(sub_mix, 0.0f, 1.0f);

    int num_samples = static_cast<int>(samplerate * (decay * 1.4f));
    if (num_samples < 100)
        num_samples = 100;

    auto* buffer = new juce::AudioBuffer<float>(1, num_samples);
    float* data = buffer->getWritePointer(0);

    double carrier_phase = 0.0;
    double mod_phase = 0.0;

    const float dt = 1.0f / static_cast<float>(samplerate);
    const double two_pi_dt = static_cast<double>(kTwoPi) * static_cast<double>(dt);

    // За время `decay` амплитуда спадает примерно до ~0.01 (-40 dB)
    const float amp_decay_factor   = std::exp(-dt * (4.6f / decay));
    const float pitch_decay_factor = std::exp(-dt / pitch_decay);
    const float fm_decay_factor    = std::exp(-dt / fm_decay);

    float amp_env   = 1.0f;
    float pitch_env = 1.0f;
    float fm_env    = 1.0f;

    for (int i = 0; i < num_samples; ++i)
    {
        const float pitch_mult = std::pow(2.0f, (pitch_semis * pitch_env) / 12.0f);
        const float cur_carrier_freq = carrier_freq * pitch_mult;
        const float cur_mod_freq = cur_carrier_freq * mod_ratio;

        const float fm_index = fm_end + (fm_start - fm_end) * fm_env;
        const float mod_sig = std::sin(static_cast<float>(mod_phase)) * fm_index;

        const float carrier_sig = std::sin(static_cast<float>(carrier_phase) + mod_sig);
        const float sub_sig = std::sin(static_cast<float>(carrier_phase));

        float sample = ((1.0f - sub_mix) * carrier_sig + sub_mix * sub_sig) * amp_env;
        if (drive > 1.0f)
            sample = std::tanh(sample * drive);

        if (!std::isfinite(sample))
            sample = 0.0f;
        data[i] = sample;

        carrier_phase += two_pi_dt * static_cast<double>(cur_carrier_freq);
        if (carrier_phase >= kTwoPi)
            carrier_phase = std::fmod(carrier_phase, kTwoPi);

        mod_phase += two_pi_dt * static_cast<double>(cur_mod_freq);
        if (mod_phase >= kTwoPi)
            mod_phase = std::fmod(mod_phase, kTwoPi);

        amp_env   *= amp_decay_factor;
        pitch_env *= pitch_decay_factor;
        fm_env    *= fm_decay_factor;
    }

    apply_buffer_fadeout(buffer, samplerate, 0.010f);
    return buffer;
}


// ===========================================================================
//  TABLA / DHOLAK  (модальный синтез)
//
//  Вставить в synth.cpp перед render_synth_sample().
//  Использует то, что уже есть в модуле: parse_synth_params, trim, Biquad,
//  get_deterministic_noise, apply_buffer_fadeout, kPi, kTwoPi.
//
//  Пара барабанов:
//    dayan  -- малый, высокий (правая рука), он же "tabla" в узком смысле
//    bayan  -- большой, низкий (левая рука), он же "baya" / "dagga"
//
//  Формулы (суффикс = bol, т.е. вид удара):
//    tabla(...)  tabla_dha(...)   na + ge, оба барабана
//    tabla_dhin(...)              tin + ge
//    tabla_na / _tin / _tun / _te / _ti   только дайан
//    tabla_ge / _ka                       только баян
//
//    dayan(...)  = tabla_na(...),  dayan_tin / dayan_tun / dayan_te / dayan_ti ...
//    bayan(...)  baya(...)  dagga(...) = tabla_ge(...),  bayan_ka ...
//
//    dholak(...) dholak_na / _tin / _te / _ge / _ka / _dha / _dhin
//
//  Строй пары:
//    freq       основной тон дайана ("Sa"), Hz           (tabla 165, dholak 310)
//    bratio     тон баяна = freq * bratio                (tabla 0.5 = октава ниже,
//                                                         0.667 = квинта, 0.75 = кварта)
//    bfreq      тон баяна напрямую, Hz (перекрывает bratio)
//    tune       транспонирование всей пары, полутоны
//
//  Дайан / баян по отдельности:
//    decay / bdecay     T60 дайана / баяна, сек
//    dlevel / bal       громкость дайана / баяна в паре
//    bend, bend_time    подъём питча баяна (ладонь), полутоны / сек (<0 = падение)
//    boom               «корпус» баяна: долгий неглиссандирующий резонанс, 0..2
//    sympathy           сочувственный резонанс второго барабана при ударе по одному, 0..0.5
//
//  Общие:
//    snap  beat  tone  drive  gain
// // ===========================================================================

namespace indian_drums
{

struct Mode
{
    float ratio;   // отношение частоты к основному тону головы
    float amp;     // относительная амплитуда
    float tau;     // относительное время затухания (1.0 = самая долгая мода)
    float glide;   // 0..1: насколько мода следует за питч-кривой
};

struct PitchCurve
{
    float drop;       // полутоны: быстрый спад после удара (tension modulation)
    float drop_tau;   // сек
    float rise;       // полутоны: медленный сдвиг (давление ладони на баян)
    float rise_tau;   // сек
};

struct Slap
{
    float freq;    // центр полосы шума, Hz
    float q;
    float tau;     // сек
    float level;   // 0 = выключено
};

struct Layer
{
    const Mode* modes;
    int n_modes;
    float t60;           // сек, время спада самой долгой моды до -60 dB
    PitchCurve pitch;
    Slap slap;
    float level;         // относительная громкость слоя
};

//enum class Stroke { Na, Tin, Tun, Te, Ti, Ge, Ka, Dha, Dhin };
enum class Stroke { Na, Tin, Tun, Te, Ti, Palm, Ge, Ka, Dha, Dhin };

template <size_t N>
constexpr int mode_count (const Mode (&)[N]) { return static_cast<int>(N); }


// ---------------------------------------------------------------------------
//  Дайан (правая, высокая голова табла).
//  Сьяхи (чёрный круг) делает спектр почти гармоническим: 1 : 2 : 3 : 4 ...
//  Na/Tin -- «недостающая» основа: слышимая высота держится на 2-3 гармониках.
// ---------------------------------------------------------------------------

// удар ладонью: ладонь нагружает мембрану -> основной тон ниже, моды негармоничные
// и быстро гаснут (глухой «бух» вместо звона); основную энергию даёт шумовое тело в слое
/*const Mode kDayanPalm[] = {
    { 0.85f, 1.00f, 1.00f, 1.0f },
    { 1.32f, 0.55f, 0.55f, 0.9f },
    { 1.85f, 0.30f, 0.35f, 0.7f },
    { 2.50f, 0.15f, 0.22f, 0.5f },
    { 3.30f, 0.06f, 0.14f, 0.4f },
};*/


const Mode kDayanPalm[] = {
    { 0.92f, 1.00f, 1.00f, 1.0f },
    { 1.38f, 0.35f, 0.45f, 0.8f },
    { 1.92f, 0.14f, 0.25f, 0.5f },
};

const Mode kDayanNa[] = {
    { 1.00f, 0.30f, 1.00f, 1.0f },
    { 2.00f, 1.00f, 0.90f, 1.0f },
    { 2.99f, 0.80f, 0.70f, 1.0f },
    { 4.01f, 0.50f, 0.50f, 1.0f },
    { 5.03f, 0.30f, 0.34f, 1.0f },
    { 6.06f, 0.18f, 0.24f, 1.0f },
    { 7.10f, 0.10f, 0.16f, 1.0f },
};

const Mode kDayanTin[] = {
    { 1.00f, 0.12f, 1.00f, 1.0f },
    { 2.00f, 0.70f, 0.85f, 1.0f },
    { 2.99f, 1.00f, 0.70f, 1.0f },
    { 4.01f, 0.75f, 0.55f, 1.0f },
    { 5.03f, 0.50f, 0.40f, 1.0f },
    { 6.06f, 0.30f, 0.28f, 1.0f },
    { 7.10f, 0.18f, 0.18f, 1.0f },
};

const Mode kDayanTun[] = {
    { 1.00f, 1.00f, 1.00f, 1.0f },
    { 2.00f, 0.35f, 0.55f, 1.0f },
    { 3.00f, 0.12f, 0.35f, 1.0f },
    { 4.01f, 0.05f, 0.20f, 1.0f },
};

// заглушённый: пальцы остаются на коже, моды слегка «разъезжаются»
const Mode kDayanTe[] = {
    { 1.00f, 0.60f, 1.00f, 1.0f },
    { 1.92f, 1.00f, 0.80f, 1.0f },
    { 2.84f, 0.80f, 0.60f, 1.0f },
    { 3.78f, 0.50f, 0.45f, 1.0f },
    { 4.70f, 0.30f, 0.30f, 1.0f },
};

// лёгкий удар кончиком указательного пальца: сухо, тонально, коротко (ti / ra)
const Mode kDayanTi[] = {
    { 1.00f, 0.50f, 1.00f, 1.0f },
    { 2.00f, 1.00f, 0.85f, 1.0f },
    { 3.00f, 0.70f, 0.65f, 1.0f },
    { 4.01f, 0.40f, 0.45f, 1.0f },
    { 5.03f, 0.20f, 0.30f, 1.0f },
};

// ---------------------------------------------------------------------------
//  Баян (левая, басовая голова табла): спектр заметно негармонический.
// ---------------------------------------------------------------------------
const Mode kBayanGe[] = {
    { 1.00f, 1.00f, 1.00f, 1.0f },
    { 1.59f, 0.42f, 0.45f, 1.0f },
    { 2.14f, 0.28f, 0.30f, 1.0f },
    { 2.65f, 0.16f, 0.20f, 0.8f },
    { 3.16f, 0.10f, 0.14f, 0.8f },
};

const Mode kBayanKa[] = {
    { 1.00f, 0.60f, 1.00f, 0.0f },
    { 1.70f, 1.00f, 0.80f, 0.0f },
    { 2.30f, 0.70f, 0.60f, 0.0f },
    { 3.00f, 0.40f, 0.40f, 0.0f },
};

// «корпус» баяна (медный / глиняный котёл): долгий резонанс чуть ниже
// основного тона барабана; не следует за глиссандо -> живое покачивание
const Mode kBayanShell[] = {
    { 0.93f, 1.00f, 1.00f, 0.0f },
    { 1.86f, 0.25f, 0.55f, 0.0f },
};

// сочувственный резонанс «молчащего» барабана пары
const Mode kSympDayan[] = {
    { 1.00f, 0.60f, 1.00f, 0.0f },
    { 2.00f, 1.00f, 0.80f, 0.0f },
    { 3.00f, 0.50f, 0.60f, 0.0f },
};

const Mode kSympBayan[] = {
    { 1.00f, 1.00f, 1.00f, 0.0f },
    { 1.59f, 0.30f, 0.50f, 0.0f },
};

// ---------------------------------------------------------------------------
//  Дхолак: обычные мембранные моды (Бессель: 1, 1.59, 2.14, 2.30, 2.65, 2.92)
//  без сьяхи, поэтому звук менее «тональный», чем у табла.
// ---------------------------------------------------------------------------
const Mode kDholakTrebleNa[] = {
    { 1.00f, 0.80f, 1.00f, 1.0f },
    { 1.59f, 1.00f, 0.80f, 1.0f },
    { 2.14f, 0.70f, 0.65f, 1.0f },
    { 2.30f, 0.50f, 0.60f, 1.0f },
    { 2.65f, 0.40f, 0.45f, 1.0f },
    { 2.92f, 0.30f, 0.40f, 1.0f },
};

const Mode kDholakTrebleTin[] = {
    { 1.00f, 1.00f, 1.00f, 1.0f },
    { 1.59f, 0.35f, 0.60f, 1.0f },
    { 2.14f, 0.20f, 0.45f, 1.0f },
    { 2.30f, 0.15f, 0.40f, 1.0f },
    { 2.65f, 0.10f, 0.30f, 1.0f },
};

const Mode kDholakTrebleTe[] = {
    { 1.00f, 0.70f, 1.00f, 1.0f },
    { 1.59f, 1.00f, 0.85f, 1.0f },
    { 2.14f, 0.80f, 0.70f, 1.0f },
    { 2.65f, 0.50f, 0.50f, 1.0f },
};

const Mode kDholakBassGe[] = {
    { 1.00f, 1.00f, 1.00f, 1.0f },
    { 1.59f, 0.55f, 0.55f, 1.0f },
    { 2.14f, 0.40f, 0.38f, 1.0f },
    { 2.30f, 0.25f, 0.30f, 1.0f },
    { 2.65f, 0.20f, 0.25f, 1.0f },
    { 2.92f, 0.12f, 0.20f, 1.0f },
};

const Mode kDholakBassKa[] = {
    { 1.00f, 0.70f, 1.00f, 0.0f },
    { 1.59f, 1.00f, 0.80f, 0.0f },
    { 2.14f, 0.70f, 0.60f, 0.0f },
    { 2.65f, 0.45f, 0.45f, 0.0f },
};


// ---------------------------------------------------------------------------
//  Определения слоёв-ударов
// ---------------------------------------------------------------------------
Layer tabla_treble_layer (Stroke s)
{
    switch (s)
    {
        case Stroke::Tin:
            return { kDayanTin, mode_count(kDayanTin), 0.80f,
                     { 0.30f, 0.010f, 0.0f, 0.1f },
                     { 5200.0f, 1.6f, 0.0035f, 0.20f }, 1.0f };
        case Stroke::Tun:
            return { kDayanTun, mode_count(kDayanTun), 1.10f,
                     { 0.45f, 0.020f, 0.0f, 0.1f },
                     { 2200.0f, 1.0f, 0.0050f, 0.10f }, 1.0f };
        case Stroke::Ti:
            return { kDayanTi, mode_count(kDayanTi), 0.15f,
                     { 0.15f, 0.008f, 0.0f, 0.1f },
                     { 4500.0f, 1.4f, 0.0030f, 0.35f }, 0.70f };
        case Stroke::Te:
            return { kDayanTe, mode_count(kDayanTe), 0.10f,
                     { 0.20f, 0.008f, 0.0f, 0.1f },
                     { 3200.0f, 1.3f, 0.0060f, 0.55f }, 0.85f };

        case Stroke::Palm:
            return { kDayanPalm, mode_count(kDayanPalm), 0.22f,
                { 1.20f, 0.020f, 0.0f, 0.10f },
                { 520.0f, 1.10f, 0.0030f, 0.25f }, 0.95f };

        case Stroke::Na:
        default:
            return { kDayanNa, mode_count(kDayanNa), 0.95f,
                     { 0.35f, 0.012f, 0.0f, 0.1f },
                     { 4200.0f, 1.4f, 0.0040f, 0.22f }, 1.0f };
    }
}

Layer tabla_bass_layer (Stroke s)
{
    if (s == Stroke::Ka)
        return { kBayanKa, mode_count(kBayanKa), 0.075f,
                 { 0.40f, 0.008f, 0.0f, 0.05f },
                 { 1300.0f, 0.8f, 0.0070f, 0.75f }, 0.85f };

    return { kBayanGe, mode_count(kBayanGe), 0.65f,
             { 0.60f, 0.012f, 2.5f, 0.10f },
             { 700.0f, 0.7f, 0.0080f, 0.18f }, 0.95f };
}

Layer dholak_treble_layer (Stroke s)
{
    switch (s)
    {
        case Stroke::Tin:
        case Stroke::Tun:
            return { kDholakTrebleTin, mode_count(kDholakTrebleTin), 0.42f,
                     { 0.50f, 0.018f, 0.0f, 0.1f },
                     { 2600.0f, 1.0f, 0.0050f, 0.20f }, 1.0f };
        case Stroke::Te:
        case Stroke::Ti:
            return { kDholakTrebleTe, mode_count(kDholakTrebleTe), 0.07f,
                     { 0.30f, 0.010f, 0.0f, 0.1f },
                     { 3500.0f, 1.0f, 0.0060f, 0.70f }, 0.85f };
        case Stroke::Na:
        default:
            return { kDholakTrebleNa, mode_count(kDholakTrebleNa), 0.30f,
                     { 0.60f, 0.020f, 0.0f, 0.1f },
                     { 2800.0f, 1.2f, 0.0045f, 0.35f }, 1.0f };
    }
}

Layer dholak_bass_layer (Stroke s)
{
    if (s == Stroke::Ka)
        return { kDholakBassKa, mode_count(kDholakBassKa), 0.09f,
                 { 0.50f, 0.010f, 0.0f, 0.05f },
                 { 950.0f, 0.7f, 0.0080f, 0.80f }, 0.85f };

    return { kDholakBassGe, mode_count(kDholakBassGe), 0.60f,
             { 1.20f, 0.025f, 1.0f, 0.08f },
             { 600.0f, 0.7f, 0.0100f, 0.20f }, 1.0f };
}


const PitchCurve kNoPitch = { 0.0f, 0.01f, 0.0f, 0.01f };
const Slap       kNoSlap  = { 1000.0f, 1.0f, 0.01f, 0.0f };

Layer bayan_shell_layer (float t60, float level)
{
    return { kBayanShell, mode_count(kBayanShell), t60, kNoPitch, kNoSlap, level };
}

Layer sympathy_layer (bool dayan, float level)
{
    if (dayan)
        return { kSympDayan, mode_count(kSympDayan), 0.60f, kNoPitch, kNoSlap, level };

    return { kSympBayan, mode_count(kSympBayan), 0.55f, kNoPitch, kNoSlap, level };
}


struct ActiveLayer
{
    Layer def;
    float f0;
    float t60;
    float level;
    uint32_t seed;
};


// ---------------------------------------------------------------------------
//  Один слой: банк затухающих синусоид (каждая мода = 2 слегка расстроенных
//  осциллятора -> живые биения) + полосовой шумовой «шлепок».
// ---------------------------------------------------------------------------
void render_layer_add (float* out, int n, int sr, const ActiveLayer& A,
                       float beat, float snap, bool is_palm = false)
{
    constexpr int kMaxModes = 12;

    struct Osc
    {
        double ph1 = 0.0, ph2 = 0.0;
        float  freq = 0.0f;
        float  amp = 0.0f;
        float  env = 1.0f;
        float  env_k = 1.0f;
        float  detune = 1.0f;
        float  glide = 1.0f;
    };

    const Layer& L = A.def;
    const float dt = 1.0f / static_cast<float>(sr);
    const float tau_scale = A.t60 / 6.908f;   // ln(1000): -60 dB
    const float max_freq = 0.45f * static_cast<float>(sr);

    Osc osc[kMaxModes];
    int count = 0;

    for (int m = 0; m < L.n_modes && count < kMaxModes; ++m)
    {
        const float f = A.f0 * L.modes[m].ratio;
        if (f >= max_freq)
            continue;

        Osc& o = osc[count++];
        o.freq  = f;
        o.amp   = L.modes[m].amp * A.level;
        const float tau = std::max(L.modes[m].tau * tau_scale, 0.0005f);
        o.env_k = std::exp(-dt / tau);
        o.glide = L.modes[m].glide;

        const float dir = (m & 1) ? -1.0f : 1.0f;
        const float d_hz = beat * dir * (0.35f + 0.22f * static_cast<float>(m));
        o.detune = 1.0f + d_hz / f;
        o.ph2 = 0.37 * static_cast<double>(m + 1);   // разные стартовые фазы второго осциллятора
        o.ph2 -= std::floor(o.ph2);
    }

    const float attack_inv = 1.0f / 0.0004f;
    const PitchCurve& P = L.pitch;
    const double two_pi = 6.283185307179586;

    for (int i = 0; i < n; ++i)
    {
        const float t = static_cast<float>(i) * dt;

        const float semis = P.drop * std::exp(-t / P.drop_tau)
        + P.rise * (1.0f - std::exp(-t / P.rise_tau));
        const float mult = std::exp2(semis * (1.0f / 12.0f));

        float sum = 0.0f;

        for (int k = 0; k < count; ++k)
        {
            Osc& o = osc[k];

            const float g = (o.glide >= 0.999f) ? mult : (o.glide <= 0.001f ? 1.0f : std::pow(mult, o.glide));
            const double inc = static_cast<double>(o.freq * g * dt);

            o.ph1 += inc;
            o.ph2 += inc * static_cast<double>(o.detune);
            o.ph1 -= std::floor(o.ph1);
            o.ph2 -= std::floor(o.ph2);

            const float s = 0.7f * static_cast<float>(std::sin(two_pi * o.ph1))
            + 0.3f * static_cast<float>(std::sin(two_pi * o.ph2));

            sum += s * o.amp * o.env;
            o.env *= o.env_k;
        }

        const float att = std::min(1.0f, t * attack_inv);
        out[i] += sum * att;
    }

    // Контактный импульс ладони (мягкий «тук» без снэрового хвоста)
    if (is_palm && snap > 0.0f)
    {
        Biquad thump_bp;
        const float thump_f = std::clamp(A.f0 * 1.8f, 180.0f, 700.0f);
        thump_bp.bandpass(static_cast<float>(sr), thump_f, 0.95f);

        const int thump_len = std::min(n, std::max(1, static_cast<int>(static_cast<float>(sr) * 0.0065f)));
        const float thump_gain = snap * A.level * 2.0f;

        for (int i = 0; i < thump_len; ++i)
        {
            const float phase = static_cast<float>(i) / static_cast<float>(thump_len);
            const float pulse = std::sin(phase * kPi);
            out[i] += thump_bp.process(pulse) * thump_gain;
        }
    }

    // Ударный шум (ладонь / подушечки пальцев)
    if (L.slap.level > 0.0f && snap > 0.0f)
    {
        Biquad bp;
        const float slap_q = is_palm ? std::max(L.slap.q, 1.2f) : L.slap.q;
        bp.bandpass(static_cast<float>(sr), std::clamp(L.slap.freq, 80.0f, max_freq), slap_q);

        uint32_t ns = A.seed ^ 0x9E3779B9u;
        if (ns == 0) ns = 1;

        const float eff_tau = is_palm ? std::min(L.slap.tau, 0.0025f) : L.slap.tau;
        const float tail_mult = is_palm ? 5.0f : 14.0f;
        const float k = std::exp(-dt / eff_tau);
        const int len = std::min(n, static_cast<int>(static_cast<float>(sr) * eff_tau * tail_mult) + 1);
        const float slap_scale = is_palm ? 0.65f : 3.0f;
        const float noise_gain = L.slap.level * snap * A.level * slap_scale;
        float env = 1.0f;

        for (int i = 0; i < len; ++i)
        {
            const float t = static_cast<float>(i) * dt;
            const float att = std::min(1.0f, t / 0.00025f);

            out[i] += bp.process(get_deterministic_noise(ns)) * env * att * noise_gain;
            env *= k;
        }
    }
}


juce::AudioBuffer<float>* mix_layers (const ActiveLayer* layers, int count, int sr,
                                      float beat, float snap, float tone, float drive, float gain,
                                      bool is_palm = false)
{
    float max_t60 = 0.05f;
    for (int i = 0; i < count; ++i)
        max_t60 = std::max(max_t60, layers[i].t60);

    int n = static_cast<int>(static_cast<float>(sr) * max_t60 * 1.05f);
    if (n < 128)
        n = 128;

    auto* buffer = new juce::AudioBuffer<float>(1, n);
    float* data = buffer->getWritePointer(0);

    for (int i = 0; i < n; ++i)
        data[i] = 0.0f;

    for (int i = 0; i < count; ++i)
        render_layer_add(data, n, sr, layers[i], beat, snap, is_palm);

    // ФНЧ
    tone = std::clamp(tone, 500.0f, 0.45f * static_cast<float>(sr));
    const float dt = 1.0f / static_cast<float>(sr);
    const float rc = 1.0f / (kTwoPi * tone);
    const float alpha = dt / (rc + dt);
    float lp = 0.0f;

    float peak = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        lp += alpha * (data[i] - lp);
        data[i] = lp;
        peak = std::max(peak, std::fabs(lp));
    }

    // нормализация, чтобы все удары имели сопоставимую громкость
    const float norm = (peak > 1.0e-6f) ? (1.0f / peak) : 1.0f;
    const float drv = std::max(drive, 0.05f);
    const float drv_norm = 1.0f / std::tanh(drv);

    for (int i = 0; i < n; ++i)
    {
        float s = std::tanh(data[i] * norm * drv) * drv_norm * gain;
        if (!std::isfinite(s))
            s = 0.0f;
        data[i] = s;
    }

    apply_buffer_fadeout(buffer, sr, 0.006f);
    return buffer;
}
//


std::string formula_name (const std::string& s)
{
    const size_t p = s.find('(');
    std::string n = trim(p == std::string::npos ? s : s.substr(0, p));

    std::transform(n.begin(), n.end(), n.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return n;
}

// "tabla_na" -> Na; без суффикса -> def
Stroke stroke_from_name (const std::string& name, Stroke def)
{
    const size_t us = name.find('_');
    if (us == std::string::npos)
        return def;

    const std::string suffix = name.substr(us + 1);

    if (suffix == "na")                          return Stroke::Na;
    if (suffix == "tin")                         return Stroke::Tin;
    if (suffix == "tun")                         return Stroke::Tun;
    if (suffix == "te" || suffix == "tit")       return Stroke::Te;
    if (suffix == "ti" || suffix == "ra" || suffix == "re")
                                                 return Stroke::Ti;
    if (suffix == "palm" || suffix == "slap")    return Stroke::Palm;
    if (suffix == "ge" || suffix == "ghe")       return Stroke::Ge;
    if (suffix == "ka" || suffix == "kat")       return Stroke::Ka;
    if (suffix == "dhin")                        return Stroke::Dhin;
    if (suffix == "dha")                         return Stroke::Dha;

    return def;
}

// формула начинается с имени name, за которым идёт '(' или '_'
bool has_name (const std::string& s, const char* name)
{
    const size_t n = std::char_traits<char>::length(name);
    return s.size() > n && s.compare(0, n, name) == 0 && (s[n] == '(' || s[n] == '_');
}

bool is_tabla_family (const std::string& s)
{
    return has_name(s, "tabla") || has_name(s, "dayan") || has_name(s, "bayan")
        || has_name(s, "baya")  || has_name(s, "dagga");
}


struct CommonParams
{
    float freq, bfreq, decay, bdecay, bend, bend_time, snap, beat, bal, dlevel;
    float boom, sympathy, tone, drive, gain;
    bool has_decay = false, has_bdecay = false, has_bend = false, has_bend_time = false;
};

CommonParams read_common (const std::string& formula_str, float def_freq, float def_bratio,
                          float def_sympathy)
{
    CommonParams c {};
    c.freq = def_freq;
    c.bfreq = 0.0f;
    c.decay = 0.0f;
    c.bdecay = 0.0f;
    c.bend = 0.0f;
    c.bend_time = 0.0f;
    c.snap = 1.0f;
    c.beat = 1.0f;
    c.bal = 1.0f;
    c.dlevel = 1.0f;
    c.boom = 1.0f;
    c.sympathy = def_sympathy;
    c.tone = 9000.0f;
    c.drive = 1.15f;
    c.gain = 0.9f;

    float bratio = def_bratio;
    float tune = 0.0f;
    bool has_bfreq = false;

    std::map<std::string, float> p = parse_synth_params(formula_str);

    if (p.count("freq"))      c.freq = p["freq"];
    if (p.count("sa"))        c.freq = p["sa"];
    if (p.count("bratio"))    bratio = p["bratio"];
    if (p.count("bfreq"))     { c.bfreq = p["bfreq"]; has_bfreq = true; }
    if (p.count("tune"))      tune = p["tune"];
    if (p.count("decay"))     { c.decay = p["decay"];         c.has_decay = true; }
    if (p.count("bdecay"))    { c.bdecay = p["bdecay"];       c.has_bdecay = true; }
    if (p.count("bend"))      { c.bend = p["bend"];           c.has_bend = true; }
    if (p.count("bend_time")) { c.bend_time = p["bend_time"]; c.has_bend_time = true; }
    if (p.count("snap"))      c.snap = p["snap"];
    if (p.count("beat"))      c.beat = p["beat"];
    if (p.count("bal"))       c.bal = p["bal"];
    if (p.count("dlevel"))    c.dlevel = p["dlevel"];
    if (p.count("boom"))      c.boom = p["boom"];
    if (p.count("sympathy"))  c.sympathy = p["sympathy"];
    if (p.count("tone"))      c.tone = p["tone"];
    if (p.count("drive"))     c.drive = p["drive"];
    if (p.count("gain"))      c.gain = p["gain"];

    c.freq = std::clamp(c.freq, 40.0f, 2500.0f);
    bratio = std::clamp(bratio, 0.1f, 1.0f);
    if (!has_bfreq)
        c.bfreq = c.freq * bratio;

    // транспонирование пары целиком
    const float tune_mult = std::exp2(std::clamp(tune, -24.0f, 24.0f) / 12.0f);
    c.freq  *= tune_mult;
    c.bfreq *= tune_mult;

    c.freq     = std::clamp(c.freq, 40.0f, 2500.0f);
    c.bfreq    = std::clamp(c.bfreq, 30.0f, 500.0f);
    c.decay    = std::clamp(c.decay, 0.0f, 4.0f);
    c.bdecay   = std::clamp(c.bdecay, 0.0f, 4.0f);
    c.snap     = std::clamp(c.snap, 0.0f, 2.0f);
    c.beat     = std::clamp(c.beat, 0.0f, 3.0f);
    c.bal      = std::clamp(c.bal, 0.0f, 3.0f);
    c.dlevel   = std::clamp(c.dlevel, 0.0f, 3.0f);
    c.boom     = std::clamp(c.boom, 0.0f, 2.0f);
    c.sympathy = std::clamp(c.sympathy, 0.0f, 0.5f);
    c.drive    = std::clamp(c.drive, 0.1f, 8.0f);
    c.gain     = std::clamp(c.gain, 0.0f, 2.0f);

    return c;
}

void add_treble (std::vector<ActiveLayer>& v, Layer def, const CommonParams& c, uint32_t seed)
{
    ActiveLayer a { def, c.freq, def.t60, def.level * c.dlevel, seed };
    if (c.has_decay && c.decay >= 0.02f)
        a.t60 = c.decay;
    v.push_back(a);
}

void add_bass (std::vector<ActiveLayer>& v, Layer def, const CommonParams& c, float bal, uint32_t seed)
{
//    if (c.has_bend && def.pitch.rise != 0.0f)
    if (c.has_bend)
        def.pitch.rise = c.bend;
    if (c.has_bend_time && c.bend_time >= 0.005f)
        def.pitch.rise_tau = c.bend_time;

    ActiveLayer a { def, c.bfreq, def.t60, def.level * bal, seed };
    if (c.has_bdecay && c.bdecay >= 0.02f)
        a.t60 = c.bdecay;
    v.push_back(a);
}

// корпус баяна: добавляется к открытым ударам (ge / dha / dhin)
void add_bayan_shell (std::vector<ActiveLayer>& v, const CommonParams& c, float bal, uint32_t seed)
{
    if (c.boom <= 0.0f)
        return;

    const float t60 = (c.has_bdecay && c.bdecay >= 0.02f ? c.bdecay : 0.65f) * 1.25f;
    v.push_back({ bayan_shell_layer(t60, 1.0f), c.bfreq, t60, 0.30f * c.boom * bal, seed });
}

// сочувственный резонанс «молчащего» барабана; вызывается сразу после add_treble / add_bass.
// Длина и громкость привязаны к ударному слою: глухие удары (te, ti, ka) остаются короткими.
void add_sympathy (std::vector<ActiveLayer>& v, const CommonParams& c, bool sound_dayan, uint32_t seed)
{
    if (c.sympathy <= 0.0f || v.empty())
        return;

    const float struck_t60 = v.back().t60;
    const float t60 = std::clamp(struck_t60 * 0.8f, 0.12f, 0.60f);
    const float level = c.sympathy * (struck_t60 < 0.30f ? 0.5f : 1.0f);
    const float f0 = sound_dayan ? c.freq : c.bfreq;

    v.push_back({ sympathy_layer(sound_dayan, 1.0f), f0, t60, level, seed });
}

} // namespace indian_drums


juce::AudioBuffer<float>* render_tabla (const std::string& formula_str, int samplerate)
{
    using namespace indian_drums;

    if (samplerate <= 0)
        samplerate = 48000;

    const std::string name = formula_name(formula_str);

    // "dayan" -> только малый барабан, "bayan/baya/dagga" -> только большой, "tabla" -> пара
    Stroke def_stroke = Stroke::Dha;
    if (name.rfind("dayan", 0) == 0)
        def_stroke = Stroke::Na;
    else if (name.rfind("baya", 0) == 0 || name.rfind("dagga", 0) == 0)
        def_stroke = Stroke::Ge;

    const Stroke stroke = stroke_from_name(name, def_stroke);

    const CommonParams c = read_common(formula_str, 165.0f, 0.5f, 0.08f);

    float tone_override = 0.0f;
    std::vector<ActiveLayer> layers;

    switch (stroke)
    {
        case Stroke::Na:
        case Stroke::Tin:
        case Stroke::Tun:
        case Stroke::Te:
        case Stroke::Ti:
            add_treble(layers, tabla_treble_layer(stroke), c, 0x1111u);
            add_sympathy(layers, c, false, 0x1F1Fu);
            break;

        case Stroke::Palm:
            add_treble(layers, tabla_treble_layer(Stroke::Palm), c, 0x2F2Fu);
            if (parse_synth_params(formula_str).count("tone") == 0)
                tone_override = 1300.0f;
        break;

        case Stroke::Ge:
            add_bass(layers, tabla_bass_layer(Stroke::Ge), c, c.bal, 0x5555u);
            add_bayan_shell(layers, c, c.bal, 0x5A5Au);
            add_sympathy(layers, c, true, 0x5F5Fu);
            break;

        case Stroke::Ka:
            add_bass(layers, tabla_bass_layer(Stroke::Ka), c, c.bal, 0x6666u);
            add_sympathy(layers, c, true, 0x6F6Fu);
            break;

        case Stroke::Dhin:
            add_treble(layers, tabla_treble_layer(Stroke::Tin), c, 0x7777u);
            add_bass(layers, tabla_bass_layer(Stroke::Ge), c, c.bal * 1.1f, 0x8888u);
            add_bayan_shell(layers, c, c.bal * 1.1f, 0x8A8Au);
            break;

        case Stroke::Dha:
        default:
            add_treble(layers, tabla_treble_layer(Stroke::Na), c, 0x9999u);
            add_bass(layers, tabla_bass_layer(Stroke::Ge), c, c.bal * 1.1f, 0xAAAAu);
            add_bayan_shell(layers, c, c.bal * 1.1f, 0xAAAAu ^ 0x5A5Au);
            break;
    }

    const bool is_palm = (stroke == Stroke::Palm);
    const float beat_eff = is_palm ? (c.beat * 0.10f) : c.beat;
    const float tone_eff = (tone_override > 0.0f) ? tone_override : c.tone;

    return mix_layers(layers.data(), static_cast<int>(layers.size()), samplerate,
                      beat_eff, c.snap, tone_eff, c.drive, c.gain, is_palm);
}


juce::AudioBuffer<float>* render_dholak (const std::string& formula_str, int samplerate)
{
    using namespace indian_drums;

    if (samplerate <= 0)
        samplerate = 48000;

    const std::string name = formula_name(formula_str);
    const Stroke stroke = stroke_from_name(name, Stroke::Dha);

    const CommonParams c = read_common(formula_str, 310.0f, 82.0f / 310.0f, 0.0f);

    std::vector<ActiveLayer> layers;

    switch (stroke)
    {
        case Stroke::Na:   add_treble(layers, dholak_treble_layer(Stroke::Na),  c, 0x1212u); break;
        case Stroke::Tin:
        case Stroke::Tun:  add_treble(layers, dholak_treble_layer(Stroke::Tin), c, 0x2323u); break;
        case Stroke::Te:
        case Stroke::Ti:   add_treble(layers, dholak_treble_layer(Stroke::Te),  c, 0x3434u); break;
        case Stroke::Ge:   add_bass  (layers, dholak_bass_layer(Stroke::Ge),    c, 1.0f, 0x4545u); break;
        case Stroke::Ka:   add_bass  (layers, dholak_bass_layer(Stroke::Ka),    c, 1.0f, 0x5656u); break;
        case Stroke::Dhin:
            add_treble(layers, dholak_treble_layer(Stroke::Tin), c, 0x6767u);
            add_bass  (layers, dholak_bass_layer(Stroke::Ge),    c, c.bal * 1.1f, 0x7878u);
            break;
        case Stroke::Dha:
        default:
            add_treble(layers, dholak_treble_layer(Stroke::Na),  c, 0x8989u);
            add_bass  (layers, dholak_bass_layer(Stroke::Ge),    c, c.bal * 1.1f, 0x9A9Au);
            break;
    }

    return mix_layers(layers.data(), static_cast<int>(layers.size()), samplerate,
                      c.beat, c.snap, c.tone, c.drive, c.gain);
}

juce::AudioBuffer<float>* render_synth_sample(const std::string& filename, int session_samplerate, bool is_filename)
{
    std::string formula_str;

    if (is_filename)
        formula_str = string_file_load(filename);
    else
        formula_str = filename;

    if (formula_str.rfind("boom(", 0) == 0)
        return render_boom(formula_str, session_samplerate);

    if (formula_str.rfind("kick(", 0) == 0)
        return render_kick(formula_str, session_samplerate);

    if (formula_str.rfind("snare(", 0) == 0)
        return render_snare(formula_str, session_samplerate);

    if (formula_str.rfind("goasnare(", 0) == 0)
        return render_goasnare(formula_str, session_samplerate);

    if (formula_str.rfind("hihat_close(", 0) == 0 || formula_str.rfind("hihat_open(", 0) == 0)
        return render_hihat(formula_str, session_samplerate);

    if (formula_str.rfind("clap(", 0) == 0)
        return render_clap(formula_str, session_samplerate);

    if (formula_str.rfind("psykick(", 0) == 0)
        return render_psytrance_kick(formula_str, session_samplerate);

    if (formula_str.rfind("psytrance_kick(", 0) == 0)
        return render_psykick(formula_str, session_samplerate);

    if (formula_str.rfind("goakick(", 0) == 0)
        return render_goakick(formula_str, session_samplerate);

    if (formula_str.rfind("coldwave_snare(", 0) == 0)
        return render_coldwave_snare(formula_str, session_samplerate);

    if (formula_str.rfind("computer_tom(", 0) == 0)
        return render_computer_tom(formula_str, session_samplerate);

    if (formula_str.rfind("computer_snare(", 0) == 0)
        return render_computer_snare(formula_str, session_samplerate);

    if (formula_str.rfind("gabber_kick(", 0) == 0)
        return render_gabber_kick(formula_str, session_samplerate);

    if (formula_str.rfind("box(", 0) == 0)
        return render_box_sound(formula_str, session_samplerate);

    if (formula_str.rfind("cowbell(", 0) == 0)
        return render_cowbell_sound(formula_str, session_samplerate);

    if (formula_str.rfind("rimshot(", 0) == 0)
        return render_rimshot(formula_str, session_samplerate);

    if (formula_str.rfind("dnb_kick(", 0) == 0)
        return render_dnb_kick(formula_str, session_samplerate);

    if (formula_str.rfind("snare_fluffy(", 0) == 0)
        return render_snare_fluffy(formula_str, session_samplerate);

    if (formula_str.rfind("ride(", 0) == 0)
        return render_ride(formula_str, session_samplerate);

    if (formula_str.rfind("metal(", 0) == 0)
        return render_crash(formula_str, session_samplerate);

    if (formula_str.rfind("glass(", 0) == 0)
        return render_glass(formula_str, session_samplerate);

    if (formula_str.rfind("crash_hybrid(", 0) == 0)
        return render_crash_hybrid(formula_str, session_samplerate);

    if (formula_str.rfind("fart(", 0) == 0)
        return render_fart(formula_str, session_samplerate);

    if (formula_str.rfind("indian_modal(", 0) == 0)
        return render_indian_modal(formula_str, session_samplerate);

    if (formula_str.rfind("indian_fm(", 0) == 0)
        return render_indian_fm(formula_str, session_samplerate);

    if (indian_drums::is_tabla_family(formula_str))   // tabla / dayan / bayan / baya / dagga
        return render_tabla(formula_str, session_samplerate);

    if (formula_str.rfind("dholak(", 0) == 0 || formula_str.rfind("dholak_", 0) == 0)
        return render_dholak(formula_str, session_samplerate);


    return nullptr;
}

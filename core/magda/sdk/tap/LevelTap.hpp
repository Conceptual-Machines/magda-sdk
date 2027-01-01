#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <memory>

#include "magda/sdk/audio/BlockPeak.hpp"
#include "magda/sdk/audio/BufferView.hpp"
#include "magda/sdk/dsp/Oversampler.hpp"

/**
 * @file LevelTap.hpp
 * @brief What a Meter op writes and a meter reads.
 *
 * The plan is topology, so a Meter op names a location and owns nothing. This
 * is what stands behind it, and the host owns it for the same reason it owns a
 * device: it outlives the plans that reference it, so a structural edit
 * somewhere else in the project does not reset a meter that was reading.
 *
 * One writer (the audio thread) and one reader (whoever draws the meter). Two
 * readers would each take part of what the other was owed, because a read is
 * destructive; that is a property of metering rather than an oversight, see
 * read(). The writer/read interleavings are modelled in specs/tla/level_tap.
 */

namespace magda::engine {

/**
 * @brief Peak and RMS level per channel, and optionally true peak, published without a lock.
 *
 * Stereo, because the plan carries no channel layouts and every audio port in
 * it is the context's channel count, which is two. A tap fed a wider block
 * reports the first two channels rather than folding them, because nothing in
 * the model says what the rest of them mean.
 */
class LevelTap {
  public:
    static constexpr int kNumChannels = 2;

    struct Levels {
        std::array<float, kNumChannels> peak{};
        /// Over every sample since the last read; 0 when none arrived.
        std::array<float, kNumChannels> rms{};
        /// 4x oversampled, never below peak. 0 unless the tap measures it.
        std::array<float, kNumChannels> truePeak{};

        float loudest() const {
            return std::max(peak[0], peak[1]);
        }
    };

    /// Measure true peak too. Allocates, so call it before the first write.
    void measureTruePeak() {
        truePeakMeter_ = std::make_unique<TruePeakMeter>();
    }

    /**
     * @brief Take the levels and start again. Off the audio thread.
     *
     * Destructive, and that is what makes a meter a meter: what it reports is
     * the loudest thing since it was last looked at, not the loudest thing in
     * whichever block the reader happened to land on. A non-destructive read
     * would let the frame rate decide how much of the signal the meter ever
     * sees, so a drum hit would show or not show depending on how busy the UI
     * was, and a meter that misses transients is worse than no meter.
     *
     * A tap nobody reads accumulates rather than growing: peak is a maximum, so
     * a meter that goes unwatched for a minute reports that minute's loudest
     * sample the next time it is read.
     *
     * Each channel is taken on its own, so a read is not one instant across the
     * two of them. A read landing between the channels of a write comes back
     * with one that has this block in it and one that does not, which on a
     * meter is a single frame where a signal shows on the left and not the
     * right. Nothing is lost to it: the channel that missed the read keeps its
     * level for the next one. Making the pair atomic means packing both floats
     * into one word, which is worth doing if that frame ever proves visible and
     * is not worth doing before.
     */
    Levels read() {
        Levels levels;
        for (std::size_t channel = 0; channel < kNumChannels; ++channel) {
            levels.peak[channel] = peaks_[channel].exchange(0.0f, std::memory_order_acq_rel);
            levels.truePeak[channel] =
                truePeaks_[channel].exchange(0.0f, std::memory_order_acq_rel);
            levels.rms[channel] =
                Energy::unpack(energies_[channel].exchange(0, std::memory_order_acq_rel)).rms();
        }
        return levels;
    }

    /**
     * @brief Fold one block into what the next read will report. Audio thread.
     *
     * A maximum rather than an assignment, so no block is lost between two
     * reads however short the blocks are and however slowly the reader polls.
     */
    void write(ConstBufferView block) {
        const auto numSamples = block.numFrames();
        if (numSamples <= 0)
            return;

        const auto channels = std::min(block.numChannels(), static_cast<int>(kNumChannels));

        for (auto channel = 0; channel < channels; ++channel) {
            const auto* samples = block.channel(channel);
            const auto peak = sdk::peakMagnitude(samples, numSamples);
            const auto squares = sdk::sumOfSquares(samples, numSamples);
            const auto truePeak =
                truePeakMeter_ != nullptr
                    ? std::max(peak, truePeakMeter_->process(channel, samples, numSamples))
                    : 0.0f;
            accumulate(channel, peak, truePeak, squares, numSamples);

            // A mono block on a stereo tap reads as the same level on both,
            // which is what it sounds like. The block's own peak rather than
            // whatever channel 0 holds by now: a read landing between the two
            // takes that slot to zero, and the transient would then reach
            // neither channel rather than both. Nothing in the engine produces
            // a mono block today, which is the argument for getting the path
            // right while nothing depends on it.
            if (channels == 1)
                accumulate(1, peak, truePeak, squares, numSamples);
        }
    }

    /// Drop what has not been read. For a meter whose signal has gone away:
    /// a device that was removed should fall to silence rather than hold its
    /// last peak until something reads it.
    void clear() {
        read();
    }

  private:
    /// A sum of squares and its sample count, in one word so that a read takes both.
    struct Energy {
        float squares = 0.0f;
        std::uint32_t frames = 0;

        static Energy unpack(std::uint64_t word) {
            return {std::bit_cast<float>(static_cast<std::uint32_t>(word >> 32)),
                    static_cast<std::uint32_t>(word)};
        }
        std::uint64_t pack() const {
            return static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(squares)) << 32 | frames;
        }
        float rms() const {
            return frames > 0 ? std::sqrt(squares / static_cast<float>(frames)) : 0.0f;
        }
    };

    struct TruePeakMeter {
        std::array<sdk::PolyphaseUpsampler, kNumChannels> upsamplers;

        TruePeakMeter() {
            for (auto& upsampler : upsamplers)
                upsampler.prepare(4, 12);
        }
        float process(int channel, const float* samples, int numSamples) {
            auto peak = 0.0f;
            auto& upsampler = upsamplers[static_cast<std::size_t>(channel)];
            for (auto i = 0; i < numSamples; ++i)
                upsampler.processSample(samples[i],
                                        [&peak](float y) { peak = std::max(peak, std::abs(y)); });
            return peak;
        }
    };

    void accumulate(int channel, float peak, float truePeak, float squares, int numSamples) {
        const auto index = static_cast<std::size_t>(channel);
        raise(peaks_[index], peak);
        if (truePeakMeter_ != nullptr)
            raise(truePeaks_[index], truePeak);
        if (std::isfinite(squares))
            addEnergy(energies_[index], squares, static_cast<std::uint32_t>(numSamples));
    }

    static void addEnergy(std::atomic<std::uint64_t>& slot, float squares, std::uint32_t frames) {
        // A tap nobody reads halves its history here, so neither half of the word overflows.
        constexpr std::uint32_t kMaxFrames = 1u << 24;

        auto current = slot.load(std::memory_order_relaxed);
        std::uint64_t next = 0;
        do {
            auto energy = Energy::unpack(current);
            if (energy.frames > kMaxFrames)
                energy = {energy.squares * 0.5f, energy.frames / 2};
            next = Energy{energy.squares + squares, energy.frames + frames}.pack();
        } while (!slot.compare_exchange_weak(current, next, std::memory_order_acq_rel,
                                             std::memory_order_relaxed));
    }

    /// Compare-and-swap rather than a plain store, because the reader may take
    /// the value between the load and the store and a store would then put back
    /// a peak that had already been reported.
    static void raise(std::atomic<float>& slot, float peak) {
        auto current = slot.load(std::memory_order_relaxed);
        while (peak > current &&
               !slot.compare_exchange_weak(current, peak, std::memory_order_acq_rel,
                                           std::memory_order_relaxed)) {
        }
    }

    std::array<std::atomic<float>, kNumChannels> peaks_{};
    std::array<std::atomic<float>, kNumChannels> truePeaks_{};
    std::array<std::atomic<std::uint64_t>, kNumChannels> energies_{};
    std::unique_ptr<TruePeakMeter> truePeakMeter_;
};

}  // namespace magda::engine

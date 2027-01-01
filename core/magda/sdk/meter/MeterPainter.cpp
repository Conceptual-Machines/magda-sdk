#include "magda/sdk/meter/MeterPainter.hpp"

#include <algorithm>

namespace magda::sdk {

namespace {

using display::Colour;
using display::ColourRole;
using display::DisplayList;
using display::LinearGradient;
using display::Rect;
using Orientation = MeterLayout::Orientation;

constexpr float kBarGap = 1.0f;
constexpr float kBarRadius = 1.0f;
constexpr float kPeakThickness = 1.5f;
constexpr float kPeakAlpha = 0.9f;
constexpr float kTickAlpha = 0.5f;
constexpr float kClipThickness = 4.0f;
/// The peak part of a bar, over its solid RMS part.
constexpr float kAboveRmsAlpha = 0.45f;
constexpr float kGradientFade = 0.03f;

/// Low to mid to high, each held with a short fade around the two zone edges.
LinearGradient meterGradient(const MeterScale& scale, const MeterLayout& layout, Rect bounds,
                             float alpha) {
    const float midPos = meterPosition(scale, layout, kMeterWarningDb);
    const float highPos = meterPosition(scale, layout, kMeterOverDb);
    const auto low = Colour::of(ColourRole::MeterLow).withAlpha(alpha);
    const auto mid = Colour::of(ColourRole::MeterMid).withAlpha(alpha);
    const auto high = Colour::of(ColourRole::MeterHigh).withAlpha(alpha);

    LinearGradient gradient;
    if (layout.orientation == Orientation::Horizontal) {
        gradient.from = {bounds.x, 0.0f};
        gradient.to = {bounds.right(), 0.0f};
    } else {
        gradient.from = {0.0f, bounds.bottom()};
        gradient.to = {0.0f, bounds.y};
    }
    gradient.stops = {
        {0.0f, low},
        {std::max(0.0f, midPos - kGradientFade), low},
        {std::min(1.0f, midPos + kGradientFade), mid},
        {std::max(0.0f, highPos - kGradientFade), mid},
        {std::min(1.0f, highPos + kGradientFade), high},
        {1.0f, high},
    };
    std::stable_sort(gradient.stops.begin(), gradient.stops.end(),
                     [](const auto& a, const auto& b) { return a.position < b.position; });
    return gradient;
}

/// The part of @p bounds from @p from to @p to, as fractions of the meter's length.
Rect spanOf(const MeterLayout& layout, Rect bounds, float from, float to) {
    if (layout.orientation == Orientation::Horizontal)
        return {bounds.x + bounds.width * from, bounds.y, bounds.width * (to - from),
                bounds.height};
    return {bounds.x, bounds.bottom() - bounds.height * to, bounds.width,
            bounds.height * (to - from)};
}

void paintBar(const MeterModel& meter, const MeterLayout& layout, Rect bounds,
              const MeterModel::Channel& channel, DisplayList& out) {
    const auto& scale = meter.scale();
    const bool horizontal = layout.orientation == Orientation::Horizontal;
    const float length = horizontal ? bounds.width : bounds.height;
    out.fillRect(bounds, Colour::of(ColourRole::Surface), kBarRadius);

    const float level = meterPosition(scale, layout, scale.gainToDb(channel.displayGain));
    if (length * level >= 1.0f)
        out.fillRect(spanOf(layout, bounds, 0.0f, level),
                     meterGradient(scale, layout, bounds, meter.hasRms() ? kAboveRmsAlpha : 1.0f),
                     kBarRadius);

    const float rms =
        std::min(level, meterPosition(scale, layout, scale.gainToDb(channel.displayRms)));
    if (length * rms >= 1.0f)
        out.fillRect(spanOf(layout, bounds, 0.0f, rms), meterGradient(scale, layout, bounds, 1.0f),
                     kBarRadius);

    const float peakPos = meterPosition(scale, layout, channel.peakDb);
    if (peakPos > 0.01f) {
        const auto colour = Colour::of(meterRoleForDb(channel.peakDb)).withAlpha(kPeakAlpha);
        if (horizontal)
            out.fillRect(
                {bounds.x + bounds.width * peakPos, bounds.y, kPeakThickness, bounds.height},
                colour);
        else
            out.fillRect(
                {bounds.x, bounds.bottom() - bounds.height * peakPos, bounds.width, kPeakThickness},
                colour);
    }

    if (channel.clipped) {
        const auto colour = Colour::of(ColourRole::MeterClip);
        if (horizontal)
            out.fillRect({bounds.right() - kClipThickness, bounds.y, kClipThickness, bounds.height},
                         colour);
        else
            out.fillRect({bounds.x, bounds.y, bounds.width, kClipThickness}, colour);
    }
}

}  // namespace

ColourRole meterRoleForDb(float db) {
    return db >= kMeterOverDb      ? ColourRole::MeterHigh
           : db >= kMeterWarningDb ? ColourRole::MeterMid
                                   : ColourRole::MeterLow;
}

float meterPosition(const MeterScale& scale, const MeterLayout& layout, float db) {
    const float base = scale.dbToPosition(db);
    if (layout.orientation != Orientation::Vertical || layout.zeroDbY < 0.0f ||
        layout.height <= 0.0f)
        return base;

    const float baseZero = scale.dbToPosition(0.0f);
    const float anchoredZero = std::clamp(1.0f - layout.zeroDbY / layout.height, 0.0f, 1.0f);

    if (base <= baseZero)
        return baseZero > 0.0f ? base * anchoredZero / baseZero : 0.0f;

    const float upperRange = 1.0f - baseZero;
    return upperRange > 0.0f ? anchoredZero + (base - baseZero) * (1.0f - anchoredZero) / upperRange
                             : 1.0f;
}

void paintMeter(const MeterModel& meter, const MeterLayout& layout, DisplayList& out) {
    out.reset(layout.width, layout.height);
    const Rect bounds{0.0f, 0.0f, layout.width, layout.height};
    // Opaque, so a container fill does not show through the bar gap and the rounded corners.
    out.fillRect(bounds, Colour::of(ColourRole::Background));

    const int numBars = meter.numChannels();
    const float zeroPos = meterPosition(meter.scale(), layout, 0.0f);
    const auto tickColour = Colour::of(ColourRole::Border).withAlpha(kTickAlpha);

    if (layout.orientation == Orientation::Horizontal) {
        const float barHeight = (layout.height - kBarGap * static_cast<float>(numBars - 1)) /
                                static_cast<float>(numBars);
        for (int i = 0; i < numBars; ++i)
            paintBar(meter, layout,
                     {0.0f, static_cast<float>(i) * (barHeight + kBarGap), layout.width, barHeight},
                     meter.channel(i), out);

        // Whole pixels, as juce::Graphics::drawVerticalLine draws.
        const auto tickX = static_cast<float>(static_cast<int>(layout.width * zeroPos));
        out.fillRect({tickX, 0.0f, 1.0f, layout.height}, tickColour);
        return;
    }

    const float barWidth =
        (layout.width - kBarGap * static_cast<float>(numBars - 1)) / static_cast<float>(numBars);
    for (int i = 0; i < numBars; ++i)
        paintBar(meter, layout,
                 {static_cast<float>(i) * (barWidth + kBarGap), 0.0f, barWidth, layout.height},
                 meter.channel(i), out);

    const auto tickY =
        static_cast<float>(static_cast<int>(layout.height - layout.height * zeroPos));
    out.fillRect({0.0f, tickY, layout.width, 1.0f}, tickColour);
}

}  // namespace magda::sdk

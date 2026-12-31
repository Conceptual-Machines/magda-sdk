#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <variant>
#include <vector>

#include "magda/sdk/waveview/WaveformView.hpp"

using Catch::Approx;
using magda::sdk::BufferWaveformSource;
using magda::sdk::PeakData;
using magda::sdk::PeakDataWaveformSource;
using magda::sdk::WaveformCursor;
using magda::sdk::WaveformMarkers;
using magda::sdk::WaveformPointer;
using magda::sdk::WaveformView;

namespace {

/// One second at 1 kHz: a ramp from 0 to 1, so a sample's value is its position.
struct Fixture {
    std::vector<float> samples;
    BufferWaveformSource source;
    WaveformView view;

    Fixture() : samples(make()), source(samples.data(), 1000) {
        view.setSize(200, 80);
        view.setSource(&source, 1.0);
        WaveformMarkers markers;
        markers.end = 1.0;
        markers.loop = true;
        markers.loopStart = 0.25;
        markers.loopEnd = 0.5;
        view.setMarkers(markers);
    }

    static std::vector<float> make() {
        std::vector<float> s(1000);
        for (std::size_t i = 0; i < s.size(); ++i)
            s[i] = static_cast<float>(i) / 1000.0f;
        return s;
    }
};

WaveformPointer at(float x, float y = 40.0f) {
    WaveformPointer p;
    p.x = x;
    p.y = y;
    return p;
}

}  // namespace

TEST_CASE("A new source fits the pane and scrolls home", "[waveview]") {
    Fixture f;
    CHECK(f.view.pixelsPerSecond() == 200.0);
    CHECK(f.view.scrollSeconds() == 0.0);
    CHECK(f.view.secondsToPixel(0.5) == 100.0f);
    CHECK(f.view.secondsToPixel(1.0) == 199.0f);
    CHECK(f.view.pixelToSeconds(100.0f) == 0.5);
    CHECK(f.view.pixelToSeconds(500.0f) == 1.0);
}

TEST_CASE("Wheel zoom keeps the time under the cursor and stops at the fit", "[waveview]") {
    Fixture f;
    f.view.zoomBy(4.0, 100.0f);
    CHECK(f.view.pixelsPerSecond() == 800.0);
    CHECK(f.view.pixelToSeconds(100.0f) == Approx(0.5));
    f.view.zoomBy(0.01, 100.0f);
    CHECK(f.view.pixelsPerSecond() == 200.0);
    CHECK(f.view.scrollSeconds() == 0.0);
    f.view.zoomBy(1000.0, 0.0f);
    CHECK(f.view.pixelsPerSecond() == 1000.0 * WaveformView::kMaxPixelsPerSample);
}

TEST_CASE("At the deepest zoom a marker lands on each sample and no column is empty",
          "[waveview]") {
    Fixture f;
    f.view.zoomBy(1e6, 0.0f);
    f.view.pointerDown(at(0.0f));
    for (int x = 0; x < 200; ++x) {
        f.view.pointerDrag(at(static_cast<float>(x)));
        const double sample = f.view.markers().start * 1000.0;
        CHECK(sample == Approx(std::round(x / WaveformView::kMaxPixelsPerSample)).margin(1e-9));
    }
    f.view.pointerUp(at(199.0f));

    // Every sample of a constant source is as loud, so no column may fall back to the middle.
    const std::vector<float> flat(1000, 1.0f);
    const BufferWaveformSource source(flat.data(), 1000);
    f.view.setSource(&source, 1.0);
    f.view.zoomBy(1e6, 0.0f);
    magda::sdk::display::DisplayList list;
    f.view.render(list);
    const magda::sdk::display::FillPath* wave = nullptr;
    for (const auto& command : list.commands())
        if (const auto* path = std::get_if<magda::sdk::display::FillPath>(&command))
            wave = path;
    REQUIRE(wave != nullptr);
    int atMiddle = 0;
    for (const auto& element : wave->path.elements())
        if (element.verb == magda::sdk::display::Path::Verb::Line)
            atMiddle += element.points[1] == 40.0f ? 1 : 0;
    CHECK(atMiddle == 0);
}

TEST_CASE("Dragging the loop bar moves both ends by the same whole samples", "[waveview]") {
    Fixture f;
    f.view.zoomBy(1e6, 60.0f);  // 0.3 s stays under pixel 60, inside the loop.
    f.view.pointerDown(at(60.0f, 2.0f));
    for (int x = 60; x < 120; ++x) {
        f.view.pointerDrag(at(static_cast<float>(x), 2.0f));
        const double moved = (f.view.markers().loopStart - 0.25) * 1000.0;
        CHECK(moved == Approx(std::round((x - 60) / 8.0)).margin(1e-9));
        CHECK((f.view.markers().loopEnd - f.view.markers().loopStart) == Approx(0.25));
    }
}

TEST_CASE("Alt-drag scrolls within the source", "[waveview]") {
    Fixture f;
    f.view.zoomBy(4.0, 0.0f);
    auto press = at(150.0f);
    press.alt = true;
    f.view.pointerDown(press);
    f.view.pointerDrag(at(50.0f));
    CHECK(f.view.scrollSeconds() == Approx(0.125));
    f.view.pointerDrag(at(-5000.0f));
    CHECK(f.view.scrollSeconds() == Approx(0.75));
    f.view.pointerUp(at(-5000.0f));
}

TEST_CASE("Command-drag up zooms in about the press", "[waveview]") {
    Fixture f;
    auto press = at(50.0f, 60.0f);
    press.command = true;
    f.view.pointerDown(press);
    auto up = at(50.0f, 20.0f);
    up.command = true;
    f.view.pointerDrag(up);
    CHECK(f.view.pixelsPerSecond() > 200.0);
    CHECK(f.view.pixelToSeconds(50.0f) == Approx(0.25).margin(1e-9));
    CHECK(f.view.cursor(up) == WaveformCursor::ZoomIn);
    f.view.pointerUp(up);
    CHECK(f.view.cursor(at(70.0f)) == WaveformCursor::Normal);
}

TEST_CASE("Markers drag where they are grabbed; shift-click places the loop start", "[waveview]") {
    Fixture f;
    CHECK(f.view.cursor(at(197.0f)) == WaveformCursor::ResizeLeftRight);
    CHECK(f.view.pointerDown(at(197.0f)).markersChanged);
    f.view.pointerDrag(at(160.0f));
    f.view.pointerUp(at(160.0f));
    CHECK(f.view.markers().end == 0.8);

    f.view.pointerDown(at(2.0f));
    f.view.pointerDrag(at(20.0f));
    f.view.pointerUp(at(20.0f));
    CHECK(f.view.markers().start == 0.1);

    auto shift = at(140.0f);
    shift.shift = true;
    f.view.pointerDown(shift);
    f.view.pointerUp(shift);
    CHECK(f.view.markers().loopStart == 0.7);
}

TEST_CASE("Loop markers on the sample's ends win the press once they come first", "[waveview]") {
    Fixture f;
    auto markers = f.view.markers();
    markers.loopStart = 0.0;
    markers.loopEnd = 1.0;
    f.view.setMarkers(markers);

    f.view.pointerDown(at(197.0f));
    f.view.pointerDrag(at(160.0f));
    f.view.pointerUp(at(160.0f));
    CHECK(f.view.markers().end == 0.8);
    CHECK(f.view.markers().loopEnd == 1.0);

    f.view.setLoopMarkersFirst(true);
    f.view.pointerDown(at(2.0f));
    f.view.pointerDrag(at(20.0f));
    f.view.pointerUp(at(20.0f));
    CHECK(f.view.markers().loopStart == 0.1);
    CHECK(f.view.markers().start == 0.0);
}

TEST_CASE("The loop bar moves the region whole, inside the source", "[waveview]") {
    Fixture f;
    CHECK(f.view.cursor(at(75.0f, 3.0f)) == WaveformCursor::DraggingHand);
    f.view.pointerDown(at(75.0f, 3.0f));
    f.view.pointerDrag(at(115.0f, 3.0f));
    CHECK(f.view.markers().loopStart == Approx(0.45));
    CHECK(f.view.markers().loopEnd == Approx(0.7));
    f.view.pointerDrag(at(500.0f, 3.0f));
    CHECK(f.view.markers().loopEnd == Approx(1.0));
    CHECK(f.view.markers().loopStart == Approx(0.75));
}

TEST_CASE("A pane that grows keeps the whole source in view", "[waveview]") {
    Fixture f;
    f.view.setSize(400, 80);
    CHECK(f.view.pixelsPerSecond() == 400.0);
}

TEST_CASE("Both sources report the loudest absolute sample", "[waveview]") {
    std::vector<float> samples(256, 0.0f);
    samples[10] = -0.75f;
    samples[200] = 0.5f;
    BufferWaveformSource exact(samples.data(), 256);
    CHECK(exact.absolutePeak(0, 64) == 0.75f);
    CHECK(exact.absolutePeak(64, 256) == 0.5f);
    CHECK(exact.absolutePeak(5, 5) == 0.0f);

    PeakData peaks(1, 256);
    const float* channels[] = {samples.data()};
    REQUIRE(peaks.addBlock(magda::ConstBufferView(channels, 1, 256), 0));
    PeakDataWaveformSource stored(peaks, 0);
    CHECK(stored.absolutePeak(0, 64) == Approx(0.75f).margin(1e-4));
    // Buckets are 64 samples, so a range inside one reads the whole bucket.
    CHECK(stored.absolutePeak(20, 30) == Approx(0.75f).margin(1e-4));
}

TEST_CASE("The scroll bar's thumb scrolls and its edges zoom", "[waveview]") {
    Fixture f;
    f.view.setChrome({.scrollBar = true});
    const float bar = 80.0f - WaveformView::kScrollBarHeight / 2.0f;

    f.view.zoomBy(4.0, 0.0f);
    f.view.pointerDown(at(25.0f, bar));
    f.view.pointerDrag(at(75.0f, bar));
    f.view.pointerUp(at(75.0f, bar));
    CHECK(f.view.scrollSeconds() == Approx(0.25));
    CHECK(f.view.pixelsPerSecond() == Approx(800.0));

    // A press on the track centres the thumb there.
    f.view.pointerDown(at(150.0f, bar));
    f.view.pointerUp(at(150.0f, bar));
    CHECK(f.view.scrollSeconds() == Approx(0.625));

    // The end edge keeps the start where it is.
    f.view.zoomBy(0.01, 0.0f);
    f.view.pointerDown(at(198.0f, bar));
    f.view.pointerDrag(at(98.0f, bar));
    CHECK(f.view.pixelsPerSecond() == Approx(400.0));
    CHECK(f.view.scrollSeconds() == 0.0);
    CHECK(f.view.markers().end == 1.0);
}

TEST_CASE("A drag on the ruler zooms about the press", "[waveview]") {
    Fixture f;
    f.view.setChrome({.ruler = true});
    CHECK(f.view.overRuler(at(50.0f, 5.0f)));
    CHECK_FALSE(f.view.overRuler(at(50.0f, 40.0f)));
    CHECK(f.view.cursor(at(50.0f, 5.0f)) == WaveformCursor::Zoom);

    f.view.pointerDown(at(100.0f, 5.0f));
    f.view.pointerDrag(at(100.0f, -40.0f));
    CHECK(f.view.pixelsPerSecond() > 200.0);
    CHECK(f.view.pixelToSeconds(100.0f) == Approx(0.5));
    CHECK(f.view.markers().start == 0.0);
}

TEST_CASE("Hidden start and end markers neither draw nor take a press", "[waveview]") {
    Fixture f;
    auto markers = f.view.markers();
    markers.startEnd = false;
    f.view.setMarkers(markers);

    magda::sdk::display::DisplayList list;
    f.view.render(list);
    for (const auto& command : list.commands()) {
        const auto* fill = std::get_if<magda::sdk::display::FillRect>(&command);
        if (fill == nullptr)
            continue;
        const auto* colour = std::get_if<magda::sdk::display::Colour>(&fill->paint);
        CHECK_FALSE(
            (colour != nullptr && (colour->role == magda::sdk::display::ColourRole::MarkerStart ||
                                   colour->role == magda::sdk::display::ColourRole::MarkerEnd)));
    }

    // At the start marker's pixel, a press finds nothing to move.
    f.view.pointerDown(at(0.0f));
    f.view.pointerDrag(at(20.0f));
    CHECK(f.view.markers().start == 0.0);

    // The loop markers still drag.
    f.view.pointerUp(at(20.0f));
    f.view.pointerDown(at(50.0f));
    f.view.pointerDrag(at(60.0f));
    CHECK(f.view.markers().loopStart == Approx(0.3));
}

TEST_CASE("showRange fits a region to the width, within the zoom's limits", "[waveview]") {
    Fixture f;

    f.view.showRange(0.25, 0.5);
    CHECK(f.view.pixelsPerSecond() == Approx(800.0));
    CHECK(f.view.scrollSeconds() == Approx(0.25));
    CHECK(f.view.pixelToSeconds(199.999f) == Approx(0.5).margin(1e-4));

    // Narrower than the deepest zoom: centred.
    f.view.showRange(0.5, 0.5001);
    CHECK(f.view.pixelsPerSecond() == Approx(f.view.maxPixelsPerSecond()));
    CHECK(f.view.scrollSeconds() == Approx(0.50005 - 0.0125));

    // Past the source: the whole of it, from home.
    f.view.showRange(-1.0, 3.0);
    CHECK(f.view.pixelsPerSecond() == Approx(200.0));
    CHECK(f.view.scrollSeconds() == Approx(0.0));

    // An empty region changes nothing.
    CHECK_FALSE(f.view.showRange(0.6, 0.6).repaint);
    CHECK(f.view.pixelsPerSecond() == Approx(200.0));
}

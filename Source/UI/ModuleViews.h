#pragma once
// The smaller views around the River:
//
//   ChoiceGrid     - a choice parameter as a grid of buttons (Style, Target), with an
//                    optional one-line description of the current choice. `onChoose`
//                    replaces the default "set the parameter" click (Target uses it to
//                    set the matching ceiling too).
//   FillPanel      - the FILL button and what it is doing: listening, analysing, the
//                    result (Push, loudness, how hard Levee works) and Undo.
//   LoudnessGauge  - a river-gauge staff: the target mark, integrated loudness, the
//                    short-term needle, true peak; LRA and PLR in Pro.
//   DownstreamPanel- one row per streaming service: how much it turns this song down
//                    (or up), and PREVIEW to hear it.
//   MeterBars      - IN, OUT (with true peak), Levee and Spillway gain reduction.
//   MonitorStrip   - MATCH, OVERFLOW, RESET meters and BYPASS.
//   DeliveryBadge  - (1.1) one line: is the master ready for its target? Click: the card.
//   DeliveryCard   - (1.1) the Delivery Check per item: verdict, reading, what to do.
//   LoudnessHistory- (1.1) the last minute: short-term and integrated loudness against the
//                    target, and the levee's gain reduction hanging from the top.

#include "Controls.h"
#include "Telemetry.h"
#include "DSP/Delivery.h"

class LeveeProcessor;

namespace lv::ui
{
class ChoiceGrid : public juce::Component
{
public:
    /** `blurbs` (optional): one line per choice, shown under the buttons. */
    ChoiceGrid (ParamContext& ctx, const juce::String& paramId, juce::StringArray blurbs = {});
    ~ChoiceGrid() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    void setColumns (int c) { columns = juce::jlimit (1, 8, c); resized(); }
    void setShowBlurb (bool b) { showBlurb = b && ! blurbs.isEmpty(); resized(); }
    void setAccent (juce::Colour c);
    void setButtonText (int index, const juce::String& text);
    /** Replaces the default click (set the parameter, one gesture). */
    std::function<void (int)> onChoose;

private:
    void update();
    ParamContext& ctx;
    juce::String paramId;
    juce::StringArray blurbs;
    std::vector<std::unique_ptr<juce::TextButton>> buttons;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    juce::Colour accent { 0xff41d9c6 };
    int columns = 4, current = 0;
    bool showBlurb = false;
};

class FillPanel : public juce::Component
{
public:
    explicit FillPanel (LeveeProcessor& p);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();
    /** One-line description of the current Fill state (also used by tests). */
    static juce::String describe (LeveeProcessor& p);

private:
    LeveeProcessor& proc;
    juce::TextButton fillButton { "FILL" }, undoButton { "UNDO" };
    juce::Rectangle<float> statusArea, progressArea;
    juce::String status;
    float progress = 0.0f;
};

class LoudnessGauge : public juce::Component
{
public:
    LoudnessGauge (LeveeProcessor& p, const Telemetry& t) : proc (p), tm (t) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;   // click: reset the meters
    void setDetailed (bool d) { detailed = d; repaint(); }

private:
    LeveeProcessor& proc;
    const Telemetry& tm;
    bool detailed = false;
};

class DownstreamPanel : public juce::Component
{
public:
    DownstreamPanel (LeveeProcessor& p, const Telemetry& t);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();

private:
    LeveeProcessor& proc;
    const Telemetry& tm;
    std::vector<std::unique_ptr<juce::TextButton>> previews;
    std::vector<juce::Rectangle<float>> rows;
    juce::Rectangle<float> note;
};

class MeterBars : public juce::Component
{
public:
    explicit MeterBars (const Telemetry& t) : tm (t) {}
    void paint (juce::Graphics&) override;
private:
    const Telemetry& tm;
};

/** Listen: MATCH, OVERFLOW, REF (1.2), RESET METERS, BYPASS; the reference track's line
    (load, name and level, level match, clear); and what you are hearing. */
class MonitorStrip : public juce::Component
{
public:
    MonitorStrip (LeveeProcessor& p, ParamContext& ctx);
    void resized() override;
    void paint (juce::Graphics&) override;
    void refresh();
    /** Opens the file chooser for a reference (also what REF does with none loaded). */
    void chooseReference();
    /** Tests: the reference line's last message (an error, or empty). */
    juce::String getReferenceMessage() const { return refMessage; }

private:
    LeveeProcessor& proc;
    juce::TextButton matchButton { "MATCH" }, overflowButton { "OVERFLOW" }, refButton { "REF" }, resetButton { "RESET METERS" };
    SwitchButton bypassButton;
    juce::TextButton loadButton { "LOAD REF" }, clearButton { "X" };
    juce::ToggleButton levelMatch { "LEVEL MATCH" };
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String refMessage;
    juce::Rectangle<float> refLine, info;
};
/** The Delivery Check for the current target and readings (message thread). */
lv::DeliveryReport currentDelivery (LeveeProcessor& p, const Telemetry& t);
/** Colour of a verdict on the dark displays. */
juce::Colour verdictColour (lv::Verdict v);

class DeliveryBadge : public juce::Component, public juce::SettableTooltipClient
{
public:
    DeliveryBadge (LeveeProcessor& p, const Telemetry& t) : proc (p), tm (t) { setRepaintsOnMouseActivity (true); }
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override { if (onClick) onClick(); }
    void refresh();
    /** One line for the badge (also used by tests). */
    static juce::String describe (const lv::DeliveryReport& r, LeveeProcessor& p);
    std::function<void()> onClick;

private:
    LeveeProcessor& proc;
    const Telemetry& tm;
    lv::Verdict verdict = lv::Verdict::Waiting;
    juce::String text;
};

class DeliveryCard : public juce::Component, private juce::Timer
{
public:
    /** `live`: refreshes itself (the Easy view's pop-up); otherwise the owner calls refresh(). */
    DeliveryCard (LeveeProcessor& p, const Telemetry& t, bool live = false);
    void paint (juce::Graphics&) override;
    void refresh();
    const lv::DeliveryReport& report() const noexcept { return rep; }

private:
    void timerCallback() override { refresh(); }
    LeveeProcessor& proc;
    const Telemetry& tm;
    lv::DeliveryReport rep;
};

class LoudnessHistory : public juce::Component
{
public:
    static constexpr int kPoints = 600;   // 60 s at 10 per second
    explicit LoudnessHistory (LeveeProcessor& p) : proc (p) {}
    /** Called every frame: keeps the deepest gain reduction, and stores a point every 0.1 s. */
    void accumulate (const Telemetry& t, float dtSeconds);
    void paint (juce::Graphics&) override;
    int pointsStored() const noexcept { return stored; }

private:
    struct Point { float shortTerm = -150.0f, integrated = -150.0f, gr = 0.0f; };
    LeveeProcessor& proc;
    std::array<Point, kPoints> points {};
    int head = 0, stored = 0;
    float clock = 0.0f, grHeld = 0.0f;
    uint32_t lastResets = 0;
};

} // namespace lv::ui

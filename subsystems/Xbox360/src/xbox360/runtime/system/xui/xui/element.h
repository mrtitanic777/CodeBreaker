#pragma once

// A live XUI element tree built from XUR scenes and skin visuals, with XUI's runtime semantics (the XDK 21256 XUI
// runtime that TU46 links was decompiled for these; NOTES.md "System UI"):
// - Transform: local = T(-pivot) S(scale) R(rotation) T(pivot) T(position); world = local x parent (row vectors).
// - Opacity multiplies down the tree; Show=false hides a subtree.
// - Anchors (17559 dash.xex's XUI, FUN_921FA608): when an element is resized, each child is placed again from its
//   anchor reference (its position, size and scale, and its parent's size, when they were last set from outside an
//   anchor pass): anchored to both edges it stretches, or with the scale flag (0x40 / 0x80) keeps its size and is
//   scaled about its pivot; anchored to one edge or the centre it moves. CenterPivot keeps the pivot at the centre.
// - Controls (XuiButton, XuiEdit, XuiListItem, ...) draw through a visual: a copy of the skin's XuiVisual named by
//   the Visual property (or the class name), sized to the control; its presenters show the control's text and image.
// - Timelines: an element's timelines animate its children (by Id) at 60 frames per second. A key's interpolation
//   applies to the segment after it: linear, none (hold), ease (a cubic Bezier of the time fraction, control points
//   from the key's ease-in/out/scale) or one of XAM's curves (quadratic ... quintic, power, sine, circular,
//   exponential, elastic, bounce; in, out or in-out), see CurveFraction in xur.h. Named frames carry commands (stop,
//   goto, gotoandplay, gotoandstop).

#include "xui/canvas.h"
#include "xui/xur.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace xui
{
    class Assets;
    struct HtmlDocument; // html.cpp

    // Whether wrapped text breaks a word after a hyphen (17559's XUI, the default) or only at spaces (1888's dash: its
    // Pictures panel keeps "Windows-based" whole where the hyphen would fit the line).
    void SetHyphenBreaks(bool on);
    // Vertical text alignment as 17559's XUI draws it (the default: dash.xex 0x922282B8, XAM 17559 0x81793ADC, both
    // the same code: bottom 0x08000000 or centre 0x1000, y0 = max(LineSpacingAdjust, -ceil(LH)) - lines x spacing
    // + height - 1, halved for centre, at least 0) or as XAM 1888's (off: 0x8193CD54, centre 0x1000 only,
    // (max(LineSpacingAdjust, -ceil(LH)) - lines x spacing + height) / 2, not clamped).
    void SetTextAlignment17559(bool on);

    class Element
    {
    public:
        // Builds the element tree of `node`; `basePackage` resolves its relative paths.
        static std::unique_ptr<Element> Create(Assets& assets, const Scene& scene, const Node& node,
                                               const std::string& basePackage, Element* parent);
        // A control created by code (as XAM creates its message boxes): `className` drawn through the skin visual
        // `visual`, sized w x h (no visual: an element drawn by its class, such as an XuiImage; 0 x 0: the visual's
        // own size). `context`: an element of the scene it is for (a list's item template), whose skin it takes
        // (Assets::FindVisual).
        static std::unique_ptr<Element> CreateControl(Assets& assets, std::string_view className,
                                                      std::string_view visual, float width, float height,
                                                      const Element* context = nullptr);
        // Makes `child` the last child of this element / takes a child back out.
        // XUI's AddChild / Unlink messages (FUN_921FA3E8 / FUN_921EF1A0): a host may send them on (message 5 or 0x20 to
        // the parent, ParentChanged to the child's tree); called after the link changed.
        using ChildLinkHook = std::function<void(Element& parent, Element& child, bool added)>;
        static void SetChildLinkHook(ChildLinkHook hook);
        Element* Adopt(std::unique_ptr<Element> child);
        // Makes `child` this element's child at position `index` (0: the first; past the end: the last), as
        // XuiElementInsertChild (export_10162) places it between two siblings.
        Element* AdoptAt(std::unique_ptr<Element> child, size_t index);
        std::unique_ptr<Element> Release(Element* child);

        // ---- Tree ----
        const std::string& ClassName() const { return className_; }
        // The class the console creates for the element and reports (DashBkgnd, SlotContainerScene ...): its
        // ClassOverride when that class is registered and derives from the node's class (the loader FUN_921E6828,
        // see SetClassResolver), else ClassName(). Behaviour still follows ClassName().
        const std::string& AuthoredClass() const { return authoredClass_.empty() ? className_ : authoredClass_; }
        const std::string& Id() const { return id_; }
        const std::string& BasePackage() const { return basePackage_; } // the package its relative paths name
        // The Id property set by code (XuiObjectSetProperty "Id", as 17559 dash 0x9218A1D0 names its Legend scene).
        void SetId(std::string id) { id_ = std::move(id); }
        Element* Parent() const { return parent_; }
        const std::vector<std::unique_ptr<Element>>& Children() const { return children_; }
        Element* Find(std::string_view id); // depth-first, this element included; visuals not searched
        Element* FindInVisual(std::string_view id); // inside this control's visual
        Element* Visual() const { return visual_.get(); }

        // ---- Properties ----
        const Value* Get(std::string_view name) const;
        void Set(std::string_view name, const Value& value);
        float GetFloat(std::string_view name, float fallback) const;
        int64_t GetInt(std::string_view name, int64_t fallback) const;
        bool GetBool(std::string_view name, bool fallback) const;
        uint32_t GetColor(std::string_view name, uint32_t fallback) const;
        std::string GetString(std::string_view name) const;
        Vec3 GetVector(std::string_view name, Vec3 fallback) const;
        void SetFloat(std::string_view name, float v);
        void SetBool(std::string_view name, bool v);
        void SetVector(std::string_view name, Vec3 v);
        void SetString(std::string_view name, std::string v);

        // XuiElement's defaults (its constructor, TU46 0x82AA2C30): 60 x 30.
        float Width() const { return GetFloat("Width", 60); }
        float Height() const { return GetFloat("Height", 30); }
        bool Shown() const { return GetBool("Show", true); }
        // The size the scene authored (before anchors or code resized the element).
        float DesignWidth() const { return designWidth_; }
        float DesignHeight() const { return designHeight_; }
        // Resizes the element; anchored children (and the visual) follow.
        void SetSize(float width, float height);
        // The messages FUN_921D4100 sends once the size has changed (XM_SIZE to the element: its class's handler,
        // its subscribers; XM_PARENT_SIZE_CHANGING; 0x80D): told to the host that runs the classes (a Lua XUI layer),
        // with the size before. Set once; none: nothing told.
        using SizeChangedHook = std::function<void(Element& e, float oldWidth, float oldHeight)>;
        static void SetSizeChangedHook(SizeChangedHook hook);
        void SetPosition(float x, float y) { SetVector("Position", { x, y, 0 }); }

        // ---- Control data (what presenters show) ----
        std::u16string text;     // control text (DataAssociation 0)
        // DataAssociation 1-15 (list items' further lines, an edit's text, ...; the Guide's community rows use up to 12).
        static constexpr int kDataSlots = 16;
        std::u16string dataText[kDataSlots];
        // An XuiEdit's formatted run (XuiEditSetTextFormatInfo 0x921F9088: count 0 clears it; vk.xex's one run, its
        // start, length, text colour and a solid background brush): drawn by the edit's text presenter.
        struct TextFormat
        {
            bool on = false;
            size_t start = 0, length = 0;
            uint32_t textColor = 0, backColor = 0; // ARGB
        } textFormat;
        std::string imagePath;   // image presenters (DataAssociation 0)
        std::string imageBase;   // package `imagePath` is relative to
        const Image* image = nullptr; // an image set by code (gamer pictures)
        const Image* dataImage[kDataSlots] = {};
        // A visual an image presenter shows in its slot instead of an image (XM_GET_SOURCE_IMAGE answering with an
        // XuiVisualCreateInstance handle: the Guide's recent players' Reputation stars), sized to the presenter.
        std::unique_ptr<Element> dataVisual[kDataSlots];
        bool focused = false, enabled = true;
        bool debugHidden = false; // left out of every frame (a runtime's layer comparisons), whatever its timelines do
        // A checked list item (XM_GET_ITEMCHECK: a read message) plays the Check form of each state (NormalCheck,
        // FocusCheck ...: MessageListItem's icons at half opacity).
        bool checked = false;
        // Builds the control's visual again from its Visual property (a timeline changed it). `lookup`: the visuals
        // looked up in that asset set instead of the element's own (XUI's visual table is one for every loaded skin;
        // an app's prefixed visuals live in the app's set).
        void RebuildVisual(Assets* lookup = nullptr);
        // XuiElementDiscardResources (0x921E3250) on this tree: with flag 0x10 every control's visual is freed and made
        // again on the control's next render (the console's XuiSceneNavigateForward / Back of a scene it unlinks,
        // FUN_921E56F8 with its XuiMessageGetDiscardFlags answer).
        void DiscardResources(uint32_t flags);
        // Plays the control's visual state (Normal, Focus, Press, ...), with XUI's fallbacks.
        void PlayVisualState(std::string_view state);
        // How many visual states have been played (XuiControl's play counter, FUN_921F46B0: the end of a press plays
        // the current state again only when its notification played none, FUN_921F6FE0).
        uint32_t VisualStatePlays() const { return visualPlays_; }
        // A value inside a property object by its dotted name ("Fill.TextureFileName", "Fill.Scale"): read, or set
        // (the object copied with that value replaced, as a timeline's key sets it). Null / false when the element's
        // class has no such object property.
        const Value* GetObjectValue(std::string_view dotted) const;
        bool SetObjectValue(std::string_view dotted, const Value& value);
        bool SetObjectValue(std::string_view dotted, const Value& value, bool indexed, uint32_t element);
        // XM 0x29 to this tree (XuiSceneNavigateFirst 0x921E80E0 sends it before the scene's initial focus; Lua's
        // InitResources): every control whose visual has not started plays its state (see StartVisual).
        void InitResources();

        // ---- Timelines ----
        // Plays this element's timeline from the named frame `from` until `to` (or until a stop command); with
        // `recurse`, children that have the same named frames play them too (as XuiElementPlayTimeline does).
        // `loop` is XuiElementPlayTimeline's bLoop: at `to` the timeline goes back to `from` (export_10384), so a range
        // that ends in a stop command rests on its first frame. XUI plays a control's visual states (0x921E25B4) and
        // a scene's transitions (0x921FDB74) so; Lua's PlayTimeline does not (0x929145F0).
        bool PlayNamed(std::string_view from, std::string_view to, bool recurse, bool loop = false);
        // XuiElementPlayTimeline by frame numbers (start = initial here): `end` -1 is the timeline's length (its last
        // key frame; XUITimeline_UpdateAnimLength). A range whose end is its start (a timeline without keys played to
        // its end) is running but never moves: export_10384 takes no time when |end - start| is under 0.1 ms
        // (0x9213381C), and nothing stops it (the console's tree: "run, frame 0"). `recurse`: children that are not
        // controls play the same numbers. A scene's to-transition without TransTo / EndTransTo frames is this with 0,
        // -1, bLoop 1 and the scene's recursion flag (FUN_921FD980).
        void PlayFrames(int start, int end, bool recurse, bool loop);
        void Advance(float seconds); // runs every playing timeline in the tree
        bool Playing() const;        // anything in the tree still animating
        bool TimelinePlaying() const { return playing_; } // this element's own timelines
        // How many times this element's own timeline has reached its end (XUI's XM_TIMELINE_END: a range's end, a
        // looped range's each time round, a stop command): a looped visual state sends it too (XuiControl's
        // FUN_921F6FE0 ends a press there).
        uint32_t TimelineEnds() const { return timelineEnds_; }
        float CurrentFrame() const { return frame_; }     // this element's own timelines' frame
        // An XuiImage's scene when its ImagePath is a scene: the file's root XuiCanvas (the scene its child), made when
        // the image is built (null for another image).
        Element* ImageScene() const { return imageScene_.get(); }
        int FindNamedFrame(std::string_view name) const;
        // XUI's start of a new scene's timelines (XuiElementPlayTimeline(h, 0, 0, -1, TRUE, TRUE): the scene
        // transition's play when a scene has no TransTo frames, 17559 dash 0x921FD980): every element's own timeline
        // from frame 0, its named frames' commands applying (a stop holds it, a goto loops it), the whole timeline
        // looping at its last key when nothing stops it. Recurses into children that are not controls and into
        // visuals without visual states (a skin's pure animations: the Blades background's BG_animation). INFER:
        // DisableTimelineRecursion is not honoured here (the Blades banner's loop group under it animates on the
        // console, started by its own class's code).
        void PlayLooping();
        // Elements made with autoplay (FUN_921E6828: XUITimeline_Play(t, 0, 0, -1, 1, 1) on each element it makes):
        // this element's and every child's own timeline from frame 0 as PlayLooping, with no recursion rule (controls'
        // children and DisableTimelineRecursion included). Used for a control's visual as it is made.
        void AutoplayTree();
        // Shows frame `frame` of this element's timelines and stays there (XuiElementPlayTimeline(h, f, f, f)).
        void ShowFrame(int frame);
        // The last key frame of this element's own timelines (0 if none).
        int LastKeyFrame() const;
        // An XuiProgressBar's value (XuiProgressBarSetValue): clamped to RangeMin..RangeMax, shown as the dash's XUI
        // does (FUN_921F3090, SHOWS): its visual's ProgressBody shows frame (value - min) * frames / (max - min), where
        // frames is ProgressBody's timeline length (INFER: its last key frame).
        void SetProgressValue(int value);
        // An XuiProgressBar's visual shows its value (FUN_921F3090): ProgressBody held, running, at the value's frame.
        void ApplyProgress();
        // An XuiSlider's value (XuiSliderSetValue, FUN_921F7EC8) and its visual's SliderBody at it (FUN_921F3220).
        void SetSliderValue(int value);
        void ApplySlider();

        // The extent of `text` laid out by this text element / presenter without a width limit: the widest line, in
        // the element's units (what XAM measures to fit a control to its text).
        int MeasureText(Assets& assets, const std::u16string& text) const;
        // XuiElementInvalidateLayout (export_10107 -> FUN_921EC6D8): this element and its ancestors are dirty; laid
        // out by the next layout pass (the dash's export_11577 on its root each frame, before drawing).
        void InvalidateLayout();
        // Message 0xBBA to the parent (FUN_921EFAF0: a child's position, show bit, cell or an XuiText's text changed):
        // a layout panel (XuiGridPanel FUN_9220F4A8, XuiTouch FUN_92215A78, XuiFlowPanel FUN_9220E210) answers with
        // export_10107, its layout invalid.
        void NotifyParentLayout();
        // export_11577 on this element now (its visual's tree included): the dirty parts laid out.
        void LayoutNow(Assets& assets);

        // ---- XuiTouch / XuiTwist (17559 dash.xex's XUI; see element.cpp "XuiTouch") ----
        // An XuiTouch's scroll offset (+8 / +0xC) and its target (+0x30 / +0x34): its content is laid out from the
        // offset rounded (FUN_92214188). SetScrollOffset is export_10462 (FUN_92213908: offset and target set, the
        // layout invalidated); ScrollToOffset export_10455 (FUN_922139F8: the target set, the content scrolled to it).
        void SetScrollOffset(float x, float y);
        void ScrollToOffset(float x, float y);
        float ScrollOffsetX() const { return scrollX_; }
        // XuiTwist's layout (FUN_9220FCD0) for `twist`: its slots (Prev9 .. Prev1, Sel, Next1 .. Next9 as the twist
        // found them, FUN_92210578), the Sel slot's index (+0x20), the current item (+0x14), the item count, `delta`
        // the slot (relative to Sel) that is to be selected. Scrolls the twist's visual's "Touch" (+0x10). Returns
        // true when the twist asks for this layout again on its next layout message (+0x30, FUN_922100A0).
        static bool LayoutTwist(Assets& assets, Element& twist, const std::vector<Element*>& slots, int selSlot,
                                int current, int count, int delta);

        // ---- Scene transitions by skin visuals (XuiTransition, 17559 dash.xex's XUI; see element.cpp) ----
        // An XuiScene's transition flags (XuiSceneElement +0x48): 1 the scene played its own transition frames
        // (FUN_921E16E8), 2 a visual transition runs (FUN_921E6BB0), 0x40 a transition started and not yet ended
        // (set by FUN_921E6BB0, cleared by FUN_921E56F8). Kept by the runtime that plays the scene's transitions.
        uint32_t sceneTransitionFlags = 0;
        // FUN_921E6BB0's visual part: the skin visual `visualName` (__XuiVisualFind 0x921E5138: the visual prefix +
        // name, then name) with subtimelines wraps this scene in a new XuiTransition element that plays the visual's
        // first subtimeline on the scene (type 1 To, 2 From, 3 BackTo, 4 BackFrom; action 0 relink, 1 unlink, 2
        // destroy). False when there is no such visual, no parent, or the parent is already a transition (the
        // caller's checks come first: flag 0x40 and XM_TRANSITION_START are the caller's).
        bool StartVisualTransition(std::string_view visualName, int type, int action);
        bool IsTransition() const { return transition_ != nullptr; }
        // The XuiTransition elements whose timeline reached its end (XM 0x0F, FUN_921FC3D8): the scene put back where
        // the transition was (its own frames played, or action relink) with its saved state; then, the scene's flag
        // 0x40 set and FUN_921F0940 true (flags & 3 clear and `dependentsDone`), its state again and `ended` (the
        // runtime's FUN_921E56F8: unlink / destroy, XM_TRANSITION_END ...); the transition element destroyed (with the
        // scene if it is still inside). Call after Advance.
        static void FinishTransitions(const std::function<bool(Element& scene)>& dependentsDone,
                                      const std::function<void(Element& scene, int type, int action)>& ended);
        ~Element();

        // ---- Rendering ----
        // Draws the tree; `toDevice` maps this element's parent's space to device pixels. `colorFactor` is the
        // parents' ColorFactor: XUI multiplies an element's ColorFactor into its visual and children, as Opacity
        // (ProfileRoot.xur's tab labels: a dark factor on a white-text label visual, the owner's 7_47_09).
        void Render(Assets& assets, Surface& canvas, const Affine& toDevice, float opacity, const ClipRect& clip,
                    uint32_t colorFactor = 0xFFFFFFFF);

    private:
        friend struct TreeDumper; // tree_dump.cpp
        Element() = default;
        void Build(Assets& assets, const Scene& scene, const Node& node, const std::string& basePackage, Element* parent);
        void ApplyAnchors(float newWidth, float newHeight); // XM_SIZE: FUN_921FA950
        void AnchorChild(Element& child, float newWidth, float newHeight); // FUN_921FA608
        void RecordAnchorRef(); // FUN_921EFA60
        void Sample(bool sounds = true); // applies the timelines at the current frame; `sounds`: File keys play
        // XuiSoundXAudio: stores a File key's value; true when it changed to a path (the sound is to play).
        static bool SetSoundFile(Element& target, const Value& value);
        static bool SetSoundCue(Element& target, const Value& value);
        void StartSound(); // hands this sound element's File to the runtime's player (host.h)
        void ApplyTrack(Element& target, const Track& track, const Value& value);
        Affine LocalTransform() const;
        Element* Control(); // the control a visual element presents data for

        void RenderSelf(Assets& assets, Surface& canvas, const Affine& toDevice, float opacity, const ClipRect& clip);
        void RenderFigure(Assets& assets, Surface& canvas, const Affine& toDevice, float opacity, const ClipRect& clip);
        void RenderImage(Assets& assets, Surface& canvas, const Affine& toDevice, float opacity, const ClipRect& clip,
                         const Image* image, uint32_t sizeMode);
        void RenderNineGrid(Assets& assets, Surface& canvas, const Affine& toDevice, float opacity, const ClipRect& clip);
        void RenderText(Assets& assets, Surface& canvas, const Affine& toDevice, float opacity, const ClipRect& clip,
                        const std::u16string& text);
        // A text's lines at `width` (XUIFONT::GetLine): start, length, width (trailing spaces off), cut (NO_WORDWRAP).
        // `typeface`: the text's typeface (null: this element's Font property).
        struct TextLine { size_t start, count; int width; bool truncated; };
        std::vector<TextLine> BreakLines(Assets& assets, const std::u16string& text, uint32_t style, int width,
                                         float pixelsPerEm, const std::string* typeface = nullptr) const;
        // An XuiHtmlElement's HTML (its Text property) laid out and drawn as 17559 dash.xex's XuiHtml does (html.cpp);
        // `html_` keeps the parsed, laid-out document.
        void RenderHtml(Assets& assets, Surface& canvas, const Affine& world, float opacity, const ClipRect& clip);
        // Its measure (message 0x3D): its width and the laid-out document's height; false when it has no document.
        bool MeasureHtml(Assets& assets, float& width, float& height);
        std::shared_ptr<HtmlDocument> PrepareHtml(Assets& assets);
        std::shared_ptr<HtmlDocument> html_;
        std::u16string PresentedText(); // what an XuiText / XuiTextPresenter draws

        // ---- Layout panels (17559 dash.xex's XUI; see element.cpp "XuiGridPanel") ----
        // One Rows / Columns entry (FUN_9220E2E0's 0x18-byte record): type 1 pixels, 2 percent, 3 star; flags 1 '+',
        // 2 '-', 4 '!', 8 value from Param<param>.
        struct GridEntry { uint32_t type = 0; float value = 0; uint32_t param = 0, flags = 0; float offset = 0, size = 0; };
        struct GridLayout
        {
            std::vector<GridEntry> rows, cols;
            float contentWidth = 0, contentHeight = 0; // +8 / +0xC
            bool measuredRows = false;                 // +0x3C: a row is '+' / '-' (never cleared)
        };
        static bool ParseGridEntries(const std::u16string& s, std::vector<GridEntry>& out); // FUN_9220E4E8
        void UpdateLayout(Assets& assets); // FUN_921EF6A0: dirty children first, then this element's own layout
        void LayoutGrid(Assets& assets);   // FUN_9220F2E0
        void LayoutTouch(Assets& assets);  // XuiTouch's 0xBBB (FUN_92214188 -> FUN_9220DF18)
        float SizeGridAxis(Assets& assets, std::vector<GridEntry>& entries, float extent, int axis); // FUN_9220EBB0
        void PlaceGridChildren(float width, float height);                                         // FUN_9220EDC8
        void Measure(Assets& assets, float& width, float& height); // message 0x3D (FUN_9220DDD8)
        std::unique_ptr<GridLayout> grid_; // an XuiGridPanel's parsed Rows / Columns
        bool layoutDirty_ = false;         // XUI's element flag 0x800000
        float scrollX_ = 0, scrollY_ = 0, scrollTargetX_ = 0, scrollTargetY_ = 0; // XuiTouch +8 / +0xC, +0x30 / +0x34

        // An XuiTransition element (FUN_921D97D0's object, 0x2C bytes): +4 action, +8 type, the saved state
        // (CollectState 0x921F7718), +0x28 done; `node` the timeline built from the visual (FUN_921E52C0).
        struct TransitionState
        {
            int type = 0, action = 0;
            bool done = false, collected = false;
            struct Saved { Track track; bool had = false; Value value; };
            std::vector<Saved> saved;
            bool hadPivot = false;
            Value pivot;
            Node node;
        };
        std::unique_ptr<TransitionState> transition_;
        void ReapplyTransitionState(Element& scene); // ReapplyState 0x921F7928

        std::string className_, id_, basePackage_;
        Assets* assets_ = nullptr; // set by Build (sounds resolve their File through it)
        Assets* visualLookup_ = nullptr; // the asset set RebuildVisual(lookup) found the visual in (an app's prefixed ones)
        const Scene* scene_ = nullptr;
        const Node* node_ = nullptr;
        float authoredW_ = 0, authoredH_ = 0;          // the size the element was made with (Build)
        float placedX_ = 0, placedY_ = 0, placedW_ = 0, placedH_ = 0; // RenderImage's last placement (the image's +0x20)
        bool placed_ = false;
        Element* parent_ = nullptr;
        Element* owner_ = nullptr; // for a visual's elements: the control the visual belongs to
        std::vector<std::unique_ptr<Element>> children_;
        std::unique_ptr<Element> visual_;
        // An XuiImage whose ImagePath is a scene (17559's DashBkgnd: "controlpack://aurascene.xur"): that scene, made
        // when first drawn, drawn in the image's place and run with it (ImageScene()).
        std::unique_ptr<Element> imageScene_;
        bool imageSceneTried_ = false;
        void MakeImageScene(Assets& assets);
        std::map<std::string, Value, std::less<>> props_;

        // Timeline playback of this element's own timelines.
        float designWidth_ = 60, designHeight_ = 30;
        // The anchor reference (element +0xC8..+0xE8, FUN_921EFA60) and XUI's element flag 0x10 (being sized / anchoring
        // its children: the children's sets do not record their reference, and the scale an anchor sets is kept).
        struct AnchorRef { Vec3 pos; float width = 0, height = 0, parentWidth = 0, parentHeight = 0, scaleX = 1, scaleY = 1; };
        AnchorRef anchorRef_;
        AnchorRef addedRef_;          // the reference as AddChild recorded it (the first record)
        bool hasAddedRef_ = false;
        bool anchoring_ = false;
        // FUN_921ED280's flag 0x20 (+0xB4), set by code on a progress bar's ProgressBody / a slider's SliderBody and
        // everything under it: this element's children are anchored with no size delta (FUN_921FA950).
        bool noAnchorDelta_ = false;
        void SetNoAnchorDeltaTree();
        void BodyNoAnchorDelta(const char* body);
        std::string authoredClass_; // ClassOverride, when the console would create it
        // XuiControl's flag 4 (set by FUN_921F0508 when it makes the visual): the visual has started. The console makes
        // a control's visual on its first XM_RENDER or XM 0x29 and plays the control's state then (FUN_921FB618).
        bool visualStarted_ = false;
        void StartVisual();
        bool visualDiscarded_ = false;
        bool FindOwnVisual(const Node*& v, const Scene*& skin, std::string& skinBase) const;
        void RemakeVisual();
        float frame_ = 0;
        int rangeStart_ = -1;      // the played range's first frame (loop: where its end returns to)
        bool rangeLoop_ = false;   // PlayNamed's loop
        bool playing_ = false;
        uint32_t timelineEnds_ = 0;
        uint32_t visualPlays_ = 0;
        bool held_ = false; // PlayFrames' range of no length: running, not moving
        bool loop_ = false; // PlayLooping: back to frame 0 after the last key
        int stopFrame_ = -1;
        // export_10384's own clock for a looped range (float milliseconds, its next named frame): whether the range's
        // end sends the time back to its start depends on float rounding (ConsoleRangeStep).
        float consoleMs_ = 0;
        int consoleNext_ = -1;
        bool consoleSynced_ = false;
        bool ConsoleRangeStep(float dtMs, bool& endReset);
        bool sampled_ = false;
        uint32_t renderFactor_ = 0xFFFFFFFF;
        Affine parentToDevice_; // the parent's space -> device, for elements drawn with a 3D transform // this element's ColorFactor times its parents' (set by Render)
    };

    // XUI's ease curve (_ComputeEaseCurve + XUISubtimeline_GotoTime): the eased fraction for time fraction t (an
    // ease key's CurveFraction).
    float EaseFraction(int easeIn, int easeOut, int easeScale, float t);

    // The loader's ClassOverride check (17559 dash FUN_921E6828): the override class is looked up (XuiFindClass, then
    // the app's class resolver); found and derived from the node's class, the element is made of it; not found, the
    // node's class stays (no error); found but not derived, the load fails (0x80300016: not modelled, the node's
    // class stays). The runtime answers "registered and derives from `baseClass`" for its classes (the dash's
    // XuiRegisterClass calls). Without a resolver the override is taken as registered.
    using ClassResolver = bool (*)(std::string_view overrideClass, std::string_view baseClass);
    void SetClassResolver(ClassResolver resolver);
}

#pragma once

// XUI tree dumps: a live element tree as text, one line per element, so two programs drawing the same screen can be
// compared numerically (Native Dashboard 17559's tools/scripts/xui_tree_diff.py). The recompiled DashRecomp writes
// the same format from the console's own XUI (DashRecomp/src/kernel/xui_tree_dump.cpp, MC_XUI_TREE_DUMP; it builds
// CodeBreaker's copy of this library, so it keeps its own copy of the few format helpers).
//
// Format (version 1), UTF-8, '\n' line ends:
//   # xui_tree 1
//   # source=<who wrote it> frame=<n> [other header fields]
//   root <index> <label>                       one per root, its elements follow (depth 0 = the root itself)
//   <depth>\t<class>\t"<id>"\t<key>=<value>... one per element, children after their parent in order
// Keys (always): pos=x,y,z size=w,h scale=x,y,z rot=x,y,z,w (the Rotation quaternion) pivot=x,y,z opacity=o
// show=0|1. Optional: scene=1 (the class derives from XuiScene), focus=1, visual=1 (a control's visual: XUI makes it
// the control's first child), text="..." (XuiText / XuiTextPresenter: the text shown), image="..." (XuiImage's
// ImagePath), tl=run|stop tlframe=<f> named="<name>" (the element's own timeline: state, current frame, the last
// named frame at or before it). Strings are quoted with \" \\ \n \t \r escaped. Floats have 3 decimals.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace xui
{
    class Element;

    // Appends `root`'s tree as root number `index` (the "root" line and its elements).
    void DumpTree(const Element& root, int index, std::string_view label, std::string& out);

    // The file header ("# xui_tree 1" and the source line).
    std::string TreeDumpHeader(std::string_view source, uint64_t frame, std::string_view extra = {});

    // Root capture: while a RenderCapture list is installed on this thread, every Element::Render call that is not
    // inside another one records its element (what a frame draws from the top: a program's scenes, the system UI).
    void BeginRenderCapture(std::vector<const Element*>* roots);
    void EndRenderCapture();

    // Used by Element::Render: records `e` when it is a top-level render and a capture is installed.
    class RenderCaptureScope
    {
    public:
        explicit RenderCaptureScope(const Element* e);
        ~RenderCaptureScope();
        RenderCaptureScope(const RenderCaptureScope&) = delete;
        RenderCaptureScope& operator=(const RenderCaptureScope&) = delete;
    };

    // A frame list: "<n>,<n>,..." where an item may also be a range "<first>-<last>[/<step>]" (step 1 by default).
    std::vector<uint64_t> ParseTreeDumpFrames(const char* spec);
    // Writes `path`: the header and each root of `roots` (labelled "<index>").
    bool WriteTreeDump(const std::string& path, std::string_view source, uint64_t frame,
                       const std::vector<const Element*>& roots);

    // Shared by both dumpers: a quoted, escaped string.
    std::string TreeDumpQuote(std::string_view utf8);
    std::string TreeDumpUtf8(std::u16string_view text);
}

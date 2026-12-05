// XUI tree dumps (tree_dump.h): our elements in the format DashRecomp writes from the console's XUI.
#include "xui/tree_dump.h"

#include "xui/element.h"
#include "xui/xur.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <format>

namespace xui
{
    namespace
    {
        thread_local std::vector<const Element*>* t_capture = nullptr;
        thread_local int t_renderDepth = 0;

        std::string F(float v)
        {
            // -0.000 and 0.000 are the same value to the diff; print 0.
            std::string s = std::format("{:.3f}", v);
            if (s == "-0.000")
                s = "0.000";
            return s;
        }

        bool DerivesFromScene(const std::string& className)
        {
            for (const ClassDef* c : ClassChain(className))
                if (std::string_view(c->name) == "XuiScene")
                    return true;
            return false;
        }
    }

    std::string TreeDumpUtf8(std::u16string_view text)
    {
        std::string out;
        for (size_t i = 0; i < text.size(); i++)
        {
            uint32_t c = text[i];
            if (c >= 0xD800 && c < 0xDC00 && i + 1 < text.size() && text[i + 1] >= 0xDC00 && text[i + 1] < 0xE000)
                c = 0x10000 + ((c - 0xD800) << 10) + (text[++i] - 0xDC00);
            if (c < 0x80)
                out += char(c);
            else if (c < 0x800)
            {
                out += char(0xC0 | c >> 6);
                out += char(0x80 | (c & 0x3F));
            }
            else if (c < 0x10000)
            {
                out += char(0xE0 | c >> 12);
                out += char(0x80 | (c >> 6 & 0x3F));
                out += char(0x80 | (c & 0x3F));
            }
            else
            {
                out += char(0xF0 | c >> 18);
                out += char(0x80 | (c >> 12 & 0x3F));
                out += char(0x80 | (c >> 6 & 0x3F));
                out += char(0x80 | (c & 0x3F));
            }
        }
        return out;
    }

    std::string TreeDumpQuote(std::string_view utf8)
    {
        std::string out = "\"";
        for (char c : utf8)
        {
            switch (c)
            {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out += c;
            }
        }
        return out + "\"";
    }

    std::string TreeDumpHeader(std::string_view source, uint64_t frame, std::string_view extra)
    {
        std::string out = "# xui_tree 1\n";
        out += std::format("# source={} frame={}", source, frame);
        if (!extra.empty())
            out += std::format(" {}", extra);
        return out + "\n";
    }

    // Friend of Element (element.h): reads the timeline state and the visual, which have no public accessors.
    struct TreeDumper
    {
        static void Line(const Element& e, int depth, bool isVisual, std::string& out)
        {
            const Vec3 pos = e.GetVector("Position", {});
            const Vec3 scale = e.GetVector("Scale", { 1, 1, 1 });
            const Vec3 pivot = e.GetVector("Pivot", {});
            Quat rot;
            if (const Value* r = e.Get("Rotation"); r && r->type == Type::kQuaternion)
                rot = r->q;
            out += std::format("{}\t{}\t{}\tpos={},{},{}\tsize={},{}\tscale={},{},{}\trot={},{},{},{}\tpivot={},{},{}"
                               "\topacity={}\tshow={}",
                               depth, e.AuthoredClass(), TreeDumpQuote(e.id_), F(pos.x), F(pos.y), F(pos.z), F(e.Width()),
                               F(e.Height()), F(scale.x), F(scale.y), F(scale.z), F(rot.x), F(rot.y), F(rot.z),
                               F(rot.w), F(pivot.x), F(pivot.y), F(pivot.z), F(e.GetFloat("Opacity", 1.0f)),
                               e.Shown() ? 1 : 0);
            if (DerivesFromScene(e.className_))
                out += "\tscene=1";
            if (e.focused)
                out += "\tfocus=1";
            if (isVisual)
                out += "\tvisual=1";
            // The text the element shows (Element::RenderSelf's choice).
            if (e.className_ == "XuiText")
                out += "\ttext=" + TreeDumpQuote(e.GetString("Text"));
            else if (e.className_ == "XuiTextPresenter")
            {
                std::u16string shown = e.text;
                if (shown.empty())
                    if (const Element* control = e.owner_)
                    {
                        const int64_t association = e.GetInt("DataAssociation", 0);
                        shown = association > 0 && association < Element::kDataSlots ? control->dataText[association]
                                                                                       : control->text;
                    }
                out += "\ttext=" + TreeDumpQuote(TreeDumpUtf8(shown));
            }
            if (e.className_ == "XuiImage")
                out += "\timage=" + TreeDumpQuote(e.GetString("ImagePath"));
            if (e.node_ && (!e.node_->timelines.empty() || !e.node_->namedFrames.empty()))
            {
                const NamedFrame* named = nullptr;
                for (const NamedFrame& f : e.node_->namedFrames)
                    if (float(f.frame) <= e.frame_ + 0.006f && (!named || f.frame >= named->frame))
                        named = &f;
                out += std::format("\ttl={}\ttlframe={}\tnamed={}", e.playing_ ? "run" : "stop", F(e.frame_),
                                   TreeDumpQuote(named ? named->name : std::string()));
            }
            out += '\n';
        }

        static void Walk(const Element& e, int depth, bool isVisual, std::string& out)
        {
            Line(e, depth, isVisual, out);
            // The console's XUI makes a control's visual its first child (XuiControlGetVisual, dash 17559 0x921E2078:
            // the first child of the control's XuiControl layer); ours keeps it apart.
            if (e.visual_)
                Walk(*e.visual_, depth + 1, true, out);
            for (const auto& c : e.children_)
                Walk(*c, depth + 1, false, out);
            // An XuiImage showing a scene (element.cpp RenderSelf): that scene, under the image.
            if (e.imageScene_)
                Walk(*e.imageScene_, depth + 1, false, out);
        }
    };

    void DumpTree(const Element& root, int index, std::string_view label, std::string& out)
    {
        out += std::format("root {} {}\n", index, label);
        TreeDumper::Walk(root, 0, false, out);
    }

    std::vector<uint64_t> ParseTreeDumpFrames(const char* spec)
    {
        std::vector<uint64_t> frames;
        if (!spec)
            return frames;
        std::string_view rest(spec);
        while (!rest.empty())
        {
            const size_t comma = rest.find(',');
            const std::string item(rest.substr(0, comma));
            rest = comma == std::string_view::npos ? std::string_view() : rest.substr(comma + 1);
            if (item.empty())
                continue;
            uint64_t first = 0, last = 0, step = 1;
            if (const size_t dash = item.find('-'); dash != std::string::npos)
            {
                first = std::strtoull(item.c_str(), nullptr, 10);
                const size_t slash = item.find('/', dash);
                last = std::strtoull(item.c_str() + dash + 1, nullptr, 10);
                if (slash != std::string::npos)
                    step = std::max<uint64_t>(1, std::strtoull(item.c_str() + slash + 1, nullptr, 10));
            }
            else
                first = last = std::strtoull(item.c_str(), nullptr, 10);
            for (uint64_t f = first; f <= last; f += step)
                frames.push_back(f);
        }
        return frames;
    }

    bool WriteTreeDump(const std::string& path, std::string_view source, uint64_t frame,
                       const std::vector<const Element*>& roots)
    {
        std::string out = TreeDumpHeader(source, frame);
        std::vector<const Element*> seen; // a root drawn twice in the frame is dumped once
        for (const Element* root : roots)
            if (std::find(seen.begin(), seen.end(), root) == seen.end())
            {
                DumpTree(*root, int(seen.size()), std::to_string(seen.size()), out);
                seen.push_back(root);
            }
        FILE* f = std::fopen(path.c_str(), "wb");
        if (!f)
            return false;
        std::fwrite(out.data(), 1, out.size(), f);
        std::fclose(f);
        return true;
    }

    void BeginRenderCapture(std::vector<const Element*>* roots)
    {
        t_capture = roots;
        t_renderDepth = 0;
    }

    void EndRenderCapture()
    {
        t_capture = nullptr;
    }

    RenderCaptureScope::RenderCaptureScope(const Element* e)
    {
        if (t_capture && t_renderDepth == 0)
            t_capture->push_back(e);
        t_renderDepth++;
    }

    RenderCaptureScope::~RenderCaptureScope()
    {
        t_renderDepth--;
    }
}

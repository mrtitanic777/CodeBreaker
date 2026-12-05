// XUI element runtime (see element.h). Semantics from the XDK 21256 XUI runtime as linked into TU46 (decompiled:
// XuiElement::UpdateXForm, XUISubtimeline_GotoTime, _ComputeEaseCurve, FillProperty::UpdateXFormV1/GetFillXForm,
// XUIDC::FillGradientTexture, XuiNineGridElement::BuildVerts, XUIFONT::DrawText/GetLine/CalculateLineSpacing/GetGlyph).

#include "xui/element.h"

#include "xui/assets.h"
#include "xui/host.h"
#include "xui/html.h"
#include "xui/tree_dump.h"
#include "log.h"

#include <algorithm>
#include <bit>
#include <functional>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <numbers>
#include <optional>
#include <set>

namespace xui
{
    namespace
    {
        std::atomic<bool> g_hyphenBreaks = true;
        std::atomic<bool> g_textAlignment17559 = true;
        std::atomic<host::SoundPlayer> g_soundPlayer = nullptr;
        std::atomic<host::CuePlayer> g_cuePlayer = nullptr;
        std::atomic<ClassResolver> g_classResolver = nullptr; // SetClassResolver

        bool IsControlClass(const std::string& className)
        {
            for (const ClassDef* c : ClassChain(className))
                if (std::string_view(c->name) == "XuiControl")
                    return true;
            return false;
        }

        // Scenes are controls in XUI's classes, but a new scene's start goes through them (each scene of the tree
        // starts its own timelines: XuiSceneCreate).
        bool IsSceneClass(const std::string& className)
        {
            for (const ClassDef* c : ClassChain(className))
                if (std::string_view(c->name) == "XuiScene")
                    return true;
            return false;
        }

        bool IsTouchClass(const std::string& className)
        {
            for (const ClassDef* c : ClassChain(className))
                if (std::string_view(c->name) == "XuiTouch")
                    return true;
            return false;
        }

        bool IsSliderClass(const std::string& className)
        {
            for (const ClassDef* c : ClassChain(className))
                if (std::string_view(c->name) == "XuiSlider")
                    return true;
            return false;
        }

        bool IsProgressBarClass(const std::string& className)
        {
            for (const ClassDef* c : ClassChain(className))
                if (std::string_view(c->name) == "XuiProgressBar")
                    return true;
            return false;
        }

        // FUN_921CD468(e, DAT_929946C4): the element is an XuiVisual (or derived).
        bool IsVisualClass(const std::string& className)
        {
            for (const ClassDef* c : ClassChain(className))
                if (std::string_view(c->name) == "XuiVisual")
                    return true;
            return false;
        }

        std::u16string Utf16(const std::string& s)
        {
            std::u16string out;
            for (size_t i = 0; i < s.size();)
            {
                uint32_t c = uint8_t(s[i]);
                int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
                c &= extra == 3 ? 0x07 : extra == 2 ? 0x0F : extra == 1 ? 0x1F : 0x7F;
                i++;
                for (int k = 0; k < extra && i < s.size(); k++, i++)
                    c = c << 6 | (uint8_t(s[i]) & 0x3F);
                if (c >= 0x10000)
                {
                    c -= 0x10000;
                    out += char16_t(0xD800 + (c >> 10));
                    out += char16_t(0xDC00 + (c & 0x3FF));
                }
                else
                    out += char16_t(c);
            }
            return out;
        }

        // Linear interpolation of two key values (InterpolateValues): numbers and vectors per component, colours per
        // channel; other types do not interpolate.
        // A glyph as a white image with its coverage as alpha and an empty texel around it, made once per glyph
        // bitmap (the font's cache keeps those for good, so the image's address is stable: a GPU surface keys its
        // textures on it).
        bool EndsWithXur(const std::string& path)
        {
            const std::string_view end = std::string_view(path).substr(path.size() - 4);
            return end[0] == '.' && (end[1] | 0x20) == 'x' && (end[2] | 0x20) == 'u' && (end[3] | 0x20) == 'r';
        }

        const Image& GlyphImage(const GlyphBitmap& g)
        {
            static std::mutex mutex;
            static std::map<const GlyphBitmap*, std::unique_ptr<Image>> images;
            std::lock_guard lock(mutex);
            std::unique_ptr<Image>& image = images[&g];
            if (!image)
            {
                image = std::make_unique<Image>();
                image->width = uint32_t(g.width + 2);
                image->height = uint32_t(g.height + 2);
                image->rgba.assign(size_t(image->width) * image->height * 4, 0);
                for (int y = 0; y < g.height; y++)
                    for (int x = 0; x < g.width; x++)
                    {
                        uint8_t* t = &image->rgba[(size_t(y + 1) * image->width + x + 1) * 4];
                        t[0] = t[1] = t[2] = 255;
                        t[3] = g.coverage[size_t(y) * g.width + x];
                    }
            }
            return *image;
        }

    }

    const Image& GlyphTexture(const GlyphBitmap& g) { return GlyphImage(g); } // html.h

    namespace
    {
        Value Interpolate(const Value& a, const Value& b, float t)
        {
            Value v = a;
            switch (a.type)
            {
            case Type::kFloat: v.f = a.f + (b.f - a.f) * t; break;
            case Type::kInteger:
            case Type::kUnsigned: v.i = int64_t(std::lround(double(a.i) + double(b.i - a.i) * t)); break;
            case Type::kVector:
                v.v = { a.v.x + (b.v.x - a.v.x) * t, a.v.y + (b.v.y - a.v.y) * t, a.v.z + (b.v.z - a.v.z) * t };
                break;
            case Type::kColor:
            {
                uint32_t out = 0;
                for (int shift = 0; shift < 32; shift += 8)
                {
                    const float ca = float((a.color >> shift) & 0xFF), cb = float((b.color >> shift) & 0xFF);
                    out |= uint32_t(std::clamp(int(ca + (cb - ca) * t + 0.5f), 0, 255)) << shift;
                }
                v.color = out;
                break;
            }
            case Type::kQuaternion:
            {
                // Spherical interpolation along the shorter arc (XMQuaternionSlerp): constant angular speed, and keys
                // of opposite sign take the short way. The skin's Loading_Small turns 90 degrees a key and two of its
                // key pairs have opposite signs (270 -> 360 as (0,0,-.707,.707) -> (0,0,0,-1)); a plain linear blend
                // turned those quarters the long way round, backwards (owner, 2026-10-21).
                Quat bq = b.q;
                float cosOmega = a.q.x * bq.x + a.q.y * bq.y + a.q.z * bq.z + a.q.w * bq.w;
                if (cosOmega < 0)
                {
                    cosOmega = -cosOmega;
                    bq = { -bq.x, -bq.y, -bq.z, -bq.w };
                }
                float wa = 1.0f - t, wb = t;
                if (cosOmega < 0.9999f)
                {
                    const float omega = std::acos(std::min(cosOmega, 1.0f));
                    const float sinOmega = std::sin(omega);
                    wa = std::sin((1.0f - t) * omega) / sinOmega;
                    wb = std::sin(t * omega) / sinOmega;
                }
                Quat q{ a.q.x * wa + bq.x * wb, a.q.y * wa + bq.y * wb, a.q.z * wa + bq.z * wb, a.q.w * wa + bq.w * wb };
                const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
                if (n > 0)
                    q = { q.x / n, q.y / n, q.z / n, q.w / n };
                v.q = q;
                break;
            }
            default: break;
            }
            return v;
        }

        // A mutable copy of a property object with one value replaced along a path ("Fill.Gradient.StopPos").
        std::shared_ptr<const Node> WithValue(const std::shared_ptr<const Node>& object, const PropTable& table,
                                              const std::vector<std::string_view>& path, size_t depth, bool indexed,
                                              uint32_t element, const Value& value)
        {
            auto copy = std::make_shared<Node>(object ? *object : Node{});
            const std::string_view name = path[depth];
            const PropDef* def = nullptr;
            for (uint32_t i = 0; i < table.count; i++)
                if (name == table.defs[i].name)
                    def = &table.defs[i];
            if (!def)
                return copy;
            auto it = std::find_if(copy->props.begin(), copy->props.end(),
                                   [&](const Property& p) { return p.def == def; });
            if (it == copy->props.end())
            {
                copy->props.push_back(Property{ def, {} });
                it = copy->props.end() - 1;
            }
            if (depth + 1 < path.size())
            {
                if (it->values.empty())
                    it->values.push_back(Value{ Type::kObject });
                it->values[0].object = WithValue(it->values[0].object, *def->sub, path, depth + 1, indexed, element, value);
            }
            else if (indexed)
            {
                if (it->values.size() <= element)
                    it->values.resize(element + 1, Value{ def->type });
                it->values[element] = value;
            }
            else
            {
                it->values.assign(1, value);
            }
            return copy;
        }

        const PropTable* ObjectTable(std::string_view className, std::string_view property)
        {
            for (const ClassDef* c : ClassChain(className))
                for (uint32_t i = 0; i < c->props.count; i++)
                    if (property == c->props.defs[i].name && c->props.defs[i].sub)
                        return c->props.defs[i].sub;
            return nullptr;
        }
    }

    void SetHyphenBreaks(bool on)
    {
        g_hyphenBreaks = on;
    }

    void SetTextAlignment17559(bool on)
    {
        g_textAlignment17559 = on;
    }

    void EaseControls(int easeIn, int easeOut, int easeScale, float& p1, float& p2)
    {
        // Control points: (s, 0) and (-s, 0) rotated by (1 - e/100) * 45 degrees, the second offset by (1, 1); the
        // curve uses their heights.
        const float s = float(easeScale) * 0.01f;
        const float aIn = (1.0f - float(easeIn) * 0.01f) * std::numbers::pi_v<float> / 4;
        const float aOut = (float(easeOut) * 0.01f - 1.0f) * -std::numbers::pi_v<float> / 4;
        p1 = s * std::sin(aIn);
        p2 = 1.0f - s * std::sin(aOut);
    }

    namespace
    {
        // XAM FUN_817a9fa0: the curve rising from 0 to 1 over t in [0, 1] (float and double steps as XAM's code).
        float Curve(Interpolation type, float p1, float p2, float t)
        {
            constexpr double kE = 2.7182817459106445; // XAM's constant (float e widened)
            constexpr float kHalfPi = 1.5707963705062866f;
            switch (type)
            {
            case Interpolation::kLinear: return t;
            case Interpolation::kEase: // the y of the cubic Bezier (0,0) (., p1) (., p2) (1,1) at parameter t
            {
                const float u = 1.0f - t;
                return ((u * p1 + p2 * t) * u * t) * 3.0f + t * t * t;
            }
            case Interpolation::kQuadratic: return t * t;
            case Interpolation::kCubic: return t * t * t;
            case Interpolation::kQuartic: return t * t * t * t;
            case Interpolation::kQuintic: return t * t * t * t * t;
            case Interpolation::kPower: return float(std::pow(double(t), double(p1)));
            case Interpolation::kSine: return 1.0f - float(std::sin(double((1.0f - t) * kHalfPi)));
            case Interpolation::kCircular: return (std::sqrt(1.0f - t * t) - 1.0f) * -1.0f;
            case Interpolation::kExponential:
                return float((double(float(std::pow(kE, double(p1 * t)))) - 1.0) /
                             (double(float(std::pow(kE, double(p1)))) - 1.0));
            case Interpolation::kElastic:
            {
                float amplitude = 0.0f; // XAM leaves it 0 for an exponent near 0
                if (p1 < -0.0001f || p1 > 0.0001f)
                    amplitude = float((double(float(std::pow(kE, double(p1 * t)))) - 1.0) /
                                      (double(float(std::pow(kE, double(p1)))) - 1.0));
                const double w = double(p2) * 6.2831854820251465 + 1.5707963705062866;
                return float(std::sin(w * double(t)) * double(amplitude));
            }
            case Interpolation::kBounce:
            {
                // Parabolic arcs; arc i (0..n) starts where 1 - x(1 - b) = b^i and is (1/b)^(n-i) high, the last one
                // peaking at t = 1.
                const float n = p1 >= 0.0f ? p1 : 0.0f;
                const float b = p2 > 1.0001f ? p2 : 1.01f;
                const float bn = float(std::pow(double(b), double(n)));
                const float oneMinusB = 1.0f - b;
                const float total = bn * 0.5f + (1.0f - bn) / oneMinusB;
                const float logB = float(std::log(double(b)));
                const double x = 1.0 - double(total * t) * (1.0 - double(b));
                const float i = float(std::floor(double(float(std::log(x) / double(logB)))));
                const float w = total * oneMinusB;
                const float start = float((1.0 - double(float(std::pow(double(b), double(i))))) / double(w));
                const float next = float((1.0 - double(float(std::pow(double(b), double(i + 1.0f))))) / double(w));
                const float mid = (next + start) * 0.5f;
                const float u = t - mid;
                const float half = mid - start;
                const float height = float(std::pow(1.0 / double(b), double(n - i)));
                return height * (-1.0f / (half * half)) * (u - half) * (half + u);
            }
            default: return 0.0f;
            }
        }
    }

    float CurveFraction(const KeyFrame& k, float t)
    {
        // XAM FUN_817aa2c0: hold jumps at the end; otherwise the curve as it is (in), mirrored (out) or both halves.
        t = std::clamp(t, 0.0f, 1.0f);
        if (k.interpolation == Interpolation::kNone)
            return t >= 0.9999f ? 1.0f : 0.0f;
        switch (k.direction)
        {
        case EaseDirection::kIn: return Curve(k.interpolation, k.p1, k.p2, t);
        case EaseDirection::kOut: return 1.0f - Curve(k.interpolation, k.p1, k.p2, 1.0f - t);
        case EaseDirection::kInOut:
            if (t >= 0.5f)
                return -(Curve(k.interpolation, k.p1, k.p2, -(t * 2.0f - 2.0f)) * 0.5f - 1.0f);
            return Curve(k.interpolation, k.p1, k.p2, t * 2.0f) * 0.5f;
        default: return 0.0f;
        }
    }

    void SetClassResolver(ClassResolver resolver)
    {
        g_classResolver = resolver;
    }

    float EaseFraction(int easeIn, int easeOut, int easeScale, float t)
    {
        KeyFrame k;
        k.interpolation = Interpolation::kEase;
        EaseControls(easeIn, easeOut, easeScale, k.p1, k.p2);
        return CurveFraction(k, t);
    }

    std::unique_ptr<Element> Element::Create(Assets& assets, const Scene& scene, const Node& node,
                                             const std::string& basePackage, Element* parent)
    {
        std::unique_ptr<Element> e(new Element());
        e->Build(assets, scene, node, basePackage, parent);
        return e;
    }

    std::unique_ptr<Element> Element::CreateControl(Assets& assets, std::string_view className, std::string_view visual,
                                                    float width, float height, const Element* context)
    {
        std::unique_ptr<Element> e(new Element());
        e->className_ = className;
        e->basePackage_ = Assets::kSkinBase;
        e->imageBase = Assets::kSkinBase;
        e->SetFloat("Width", width);
        e->SetFloat("Height", height);
        if (visual.empty()) // an element drawn by its class (XuiImage)
            return e;
        e->SetString("Visual", std::string(visual));
        const Node* v = nullptr;
        const Scene* skin = nullptr;
        std::string skinBase;
        // As FindOwnVisual: the context's visual prefix first (XM_GET_VISUAL_PREFIX, answered by the nearest element
        // that has one; an app's prefixed skin visuals, the social app's SetSocialVisualPrefix), then the name.
        std::string prefix;
        for (const Element* p = context; p && prefix.empty(); p = p->parent_ ? p->parent_ : p->owner_)
            prefix = p->GetString("VisualPrefix");
        Assets& prefixed = context && context->visualLookup_ ? *context->visualLookup_ : assets;
        if (context)
            e->visualLookup_ = context->visualLookup_;
        const bool found =
            (!prefix.empty() && !visual.starts_with(prefix) &&
             prefixed.FindVisual(prefix + std::string(visual), v, skin, skinBase, context->scene_, context->basePackage_)) ||
            assets.FindVisual(visual, v, skin, skinBase, context ? context->scene_ : nullptr,
                              context ? std::string_view(context->basePackage_) : std::string_view());
        if (found)
        {
            e->visual_.reset(new Element());
            e->visual_->owner_ = e.get();
            e->visual_->Build(assets, *skin, *v, skinBase, nullptr);
            if (width <= 0 || height <= 0) // the visual's own size
            {
                e->SetFloat("Width", e->visual_->DesignWidth());
                e->SetFloat("Height", e->visual_->DesignHeight());
            }
            else
                e->visual_->SetSize(width, height);
        }
        else
            Log("System UI: skin visual {} is missing", visual);
        return e;
    }

    namespace
    {
        Element::ChildLinkHook& LinkHook()
        {
            static Element::ChildLinkHook hook;
            return hook;
        }
    }

    void Element::SetChildLinkHook(ChildLinkHook hook)
    {
        LinkHook() = std::move(hook);
    }

    Element* Element::Adopt(std::unique_ptr<Element> child)
    {
        child->parent_ = this;
        children_.push_back(std::move(child));
        Element* added = children_.back().get();
        added->RecordAnchorRef(); // AddChild (FUN_921FA3E8 -> FUN_921EFA60): against this parent's size
        if (grid_)
            InvalidateLayout(); // AddChild (FUN_921FA3E8)
        if (LinkHook())
            LinkHook()(*this, *added, true);
        return added;
    }

    Element* Element::AdoptAt(std::unique_ptr<Element> child, size_t index)
    {
        if (index >= children_.size())
            return Adopt(std::move(child));
        child->parent_ = this;
        Element* added = children_.insert(children_.begin() + ptrdiff_t(index), std::move(child))->get();
        added->RecordAnchorRef();
        if (grid_)
            InvalidateLayout();
        if (LinkHook())
            LinkHook()(*this, *added, true);
        return added;
    }

    std::unique_ptr<Element> Element::Release(Element* child)
    {
        for (auto it = children_.begin(); it != children_.end(); ++it)
            if (it->get() == child)
            {
                std::unique_ptr<Element> out = std::move(*it);
                children_.erase(it);
                out->parent_ = nullptr;
                if (grid_)
                    InvalidateLayout();
                if (LinkHook())
                    LinkHook()(*this, *out, false);
                return out;
            }
        return nullptr;
    }

    void Element::Build(Assets& assets, const Scene& scene, const Node& node, const std::string& basePackage,
                        Element* parent)
    {
        className_ = node.className;
        id_ = node.Id();
        basePackage_ = basePackage;
        assets_ = &assets;
        scene_ = &scene;
        node_ = &node;
        parent_ = parent;
        if (parent)
            owner_ = parent->owner_; // a visual's elements present data for the visual's control
        for (const Property& p : node.props)
            if (!p.values.empty())
                props_[p.def->name] = p.values.front();
        designWidth_ = Width();
        designHeight_ = Height();
        authoredClass_ = GetString("ClassOverride");
        if (const ClassResolver resolve = g_classResolver.load(); resolve && !authoredClass_.empty() &&
                                                                  authoredClass_ != className_ &&
                                                                  !resolve(authoredClass_, className_))
            authoredClass_.clear(); // FUN_921E6828: not registered (or not derived): the node's class
        // CenterPivot's setter (FUN_921F6820 -> FUN_921CBED8): the pivot at the element's centre, (w/2, h/2, 0).
        authoredW_ = Width();
        authoredH_ = Height();
        if (GetBool("CenterPivot", false))
            SetVector("Pivot", { Width() * 0.5f, Height() * 0.5f, 0.0f });
        RecordAnchorRef(); // its parent's size as authored: the console records it when the child is added
        // Indexed properties (gradient stops) live inside property objects; element properties are never indexed.
        for (const Node& child : node.children)
            children_.push_back(Create(assets, scene, child, basePackage, this));
        if (IsControlClass(className_))
        {
            text = Utf16(GetString("Text"));
            imagePath = GetString("ImagePath");
            imageBase = basePackage;
            const Node* v = nullptr;
            const Scene* skin = nullptr;
            std::string skinBase;
            if (FindOwnVisual(v, skin, skinBase))
            {
                visual_.reset(new Element());
                visual_->owner_ = this;
                visual_->Build(assets, *skin, *v, skinBase, nullptr);
                visual_->SetSize(Width(), Height());
                visual_->AutoplayTree(); // made with autoplay: see RebuildVisual
                if (IsProgressBarClass(className_))
                    ApplyProgress();
            }
        }
        if (className_ == "XuiGridPanel")
        {
            // Rows / Columns as their setters parse them (a string the grammar rejects: no entries); laid out when
            // first drawn.
            grid_ = std::make_unique<GridLayout>();
            ParseGridEntries(Utf16(GetString("Rows")), grid_->rows);
            ParseGridEntries(Utf16(GetString("Columns")), grid_->cols);
            InvalidateLayout();
        }
        MakeImageScene(assets);
        // The first frame of every timeline applies at creation (XUI samples frame 0). Sounds stay silent while a tree
        // loads (XUI flags the object being created, 0x921E6828, and _SetFile does not play then).
        if (!node.timelines.empty())
            Sample(false);
    }

    Element* Element::Control()
    {
        return owner_;
    }

    Element* Element::Find(std::string_view id)
    {
        if (id_ == id)
            return this;
        for (auto& c : children_)
            if (Element* f = c->Find(id))
                return f;
        return nullptr;
    }

    Element* Element::FindInVisual(std::string_view id)
    {
        return visual_ ? visual_->Find(id) : nullptr;
    }

    const Value* Element::Get(std::string_view name) const
    {
        const auto it = props_.find(name);
        return it == props_.end() ? nullptr : &it->second;
    }

    void Element::Set(std::string_view name, const Value& value)
    {
        Value& slot = props_[std::string(name)];
        if (!grid_ && name != "Column" && name != "Row" && name != "ColumnSpan" && name != "RowSpan" && name != "Show")
        {
            slot = value;
            return;
        }
        // Layout panels: a changed layout value invalidates the layout (17559 dash.xex's XUI).
        const Value old = slot;
        slot = value;
        const bool changed = old.type != value.type || old.b != value.b || old.f != value.f || old.i != value.i || old.s != value.s;
        if (name == "Show")
        {
            // XuiElement's XM 0x12 (sub_921FFE48): a changed show bit sends 0xBBA to the parent (sub_921EFAF0); a grid
            // panel answers with export_10107 (FUN_9220F4A8).
            if (changed)
                NotifyParentLayout();
            return;
        }
        if (name == "Column" || name == "Row" || name == "ColumnSpan" || name == "RowSpan")
        {
            // A child's cell (setters 0x921CF240..58 -> 0x921CF1C0) sends 0xBBA to its parent; a grid panel
            // answers with export_10107 (FUN_9220F4A8).
            NotifyParentLayout();
            return;
        }
        if (name == "Rows" || name == "Columns")
        {
            // FUN_9220E5F8 / FUN_9220E698: a string the grammar rejects leaves the old one (and its entries).
            std::vector<GridEntry> entries;
            if (value.type != Type::kString || !ParseGridEntries(Utf16(value.s), entries))
            {
                slot = old;
                return;
            }
            (name == "Rows" ? grid_->rows : grid_->cols) = std::move(entries);
            InvalidateLayout();
        }
        else if (name == "CellSpacing" && value.type == Type::kFloat && value.f < 0.0f)
            slot = old; // FUN_9220E738 rejects a negative spacing
        else if (changed && (name == "CellSpacing" || name == "Param0" || name == "Param1" || name == "Param2" ||
                             name == "Param3" || name == "Width" || name == "Height"))
            InvalidateLayout(); // FUN_9220E738 / FUN_9220E798; a size change: message 0x10 in FUN_9220F4A8
    }

    float Element::GetFloat(std::string_view name, float fallback) const
    {
        const Value* v = Get(name);
        return v && v->type == Type::kFloat ? v->f : fallback;
    }

    int64_t Element::GetInt(std::string_view name, int64_t fallback) const
    {
        const Value* v = Get(name);
        return v && (v->type == Type::kInteger || v->type == Type::kUnsigned) ? v->i : fallback;
    }

    bool Element::GetBool(std::string_view name, bool fallback) const
    {
        const Value* v = Get(name);
        return v && v->type == Type::kBool ? v->b : fallback;
    }

    uint32_t Element::GetColor(std::string_view name, uint32_t fallback) const
    {
        const Value* v = Get(name);
        return v && v->type == Type::kColor ? v->color : fallback;
    }

    std::string Element::GetString(std::string_view name) const
    {
        const Value* v = Get(name);
        return v && v->type == Type::kString ? v->s : std::string();
    }

    Vec3 Element::GetVector(std::string_view name, Vec3 fallback) const
    {
        const Value* v = Get(name);
        return v && v->type == Type::kVector ? v->v : fallback;
    }

    void Element::SetFloat(std::string_view name, float v)
    {
        Value value{ Type::kFloat };
        value.f = v;
        Set(name, value);
    }

    void Element::SetBool(std::string_view name, bool v)
    {
        Value value{ Type::kBool };
        value.b = v;
        Set(name, value);
    }

    void Element::SetVector(std::string_view name, Vec3 v)
    {
        // The Scale setter (FUN_921EF438): outside an anchor pass (flag 0x10 clear), an axis its anchors scale (both
        // edges with 0x40 / 0x80) keeps the anchors' scale; a timeline or code cannot set it. A changed scale, set from
        // outside an anchor pass under a parent flagged 0x20 (noAnchorDelta_), is taken back to the parent's recorded
        // size: x by ref width / width when anchored to both side edges, y likewise for top and bottom.
        if (name == "Scale")
        {
            const uint32_t a = uint32_t(GetInt("Anchor", 0));
            const Vec3 current = GetVector("Scale", { 1, 1, 1 });
            const bool both = (a & 5) == 5, bothY = (a & 10) == 10;
            if (!anchoring_)
            {
                if (both && (a & 0x40))
                    v.x = current.x;
                if (bothY && (a & 0x80))
                    v.y = current.y;
            }
            if ((v.x != current.x || v.y != current.y || v.z != current.z) && parent_ && !anchoring_ &&
                parent_->noAnchorDelta_)
            {
                if (both)
                    v.x = parent_->anchorRef_.width / parent_->Width() * v.x;
                if (bothY)
                    v.y = parent_->anchorRef_.height / parent_->Height() * v.y;
            }
        }
        // The Position setter (FUN_921FA2C0): under a parent flagged 0x20 whose recorded size is not 0, x and y are
        // scaled by the parent's size over that recorded size; a changed position sends 0xBBA to the parent
        // (FUN_921EFAF0); then the reference is recorded (FUN_921EFA60).
        bool moved = false;
        if (name == "Position")
        {
            if (parent_ && parent_->noAnchorDelta_ && parent_->anchorRef_.width != 0.0f &&
                parent_->anchorRef_.height != 0.0f)
            {
                v.x = parent_->Width() / parent_->anchorRef_.width * v.x;
                v.y = parent_->Height() / parent_->anchorRef_.height * v.y;
            }
            const Vec3 old = GetVector("Position", {});
            moved = old.x != v.x || old.y != v.y || old.z != v.z;
        }
        Value value{ Type::kVector };
        value.v = v;
        Set(name, value);
        if (name == "Position")
        {
            if (moved)
                NotifyParentLayout();
            RecordAnchorRef();
        }
    }

    void Element::SetString(std::string_view name, std::string v)
    {
        Value value{ Type::kString };
        value.s = std::move(v);
        Set(name, value);
    }

    namespace
    {
        Element::SizeChangedHook& SizeHook()
        {
            static Element::SizeChangedHook hook;
            return hook;
        }
    }

    void Element::SetSizeChangedHook(SizeChangedHook hook)
    {
        SizeHook() = std::move(hook);
    }

    void Element::SetSize(float width, float height)
    {
        // The Width / Height setters (FUN_921D4100 and its callers 0x921D4310 / 0x921D4370; XuiElementSetBounds): a
        // negative size is 0; the element, flagged 0x10, gets XM_SIZE, whose handler (FUN_921FC330) places its
        // children again from their anchor references (FUN_921FA950); a changed size moves a CenterPivot pivot to
        // the centre (FUN_921CBED8); then the element records its own reference (FUN_921EFA60).
        width = std::max(0.0f, width);
        height = std::max(0.0f, height);
        const bool changed = Width() != width || Height() != height;
        const bool wasAnchoring = anchoring_;
        anchoring_ = true;
        SetFloat("Width", width);
        SetFloat("Height", height);
        ApplyAnchors(width, height);
        anchoring_ = wasAnchoring;
        if (changed && GetBool("CenterPivot", false))
            SetVector("Pivot", { width * 0.5f, height * 0.5f, 0.0f });
        // The console's visual is the control's first child, sized with it (XuiVisualElement::Resize, 0x921FC150).
        const float oldWidth = changed ? anchorRef_.width : width, oldHeight = changed ? anchorRef_.height : height;
        if (visual_)
            visual_->SetSize(width, height);
        RecordAnchorRef();
        if (changed && SizeHook())
            SizeHook()(*this, oldWidth, oldHeight);
    }

    void Element::RecordAnchorRef()
    {
        // FUN_921EFA60: not while the parent is anchoring its children (its flag 0x10). +0xD4/+0xD8 the size, +0xDC/
        // +0xE0 the parent's size (FUN_923331C8; kept without a parent), +0xC8 the position, +0xE4/+0xE8 the scale.
        if (parent_ && parent_->anchoring_)
            return;
        anchorRef_.pos = GetVector("Position", {});
        anchorRef_.width = Width();
        anchorRef_.height = Height();
        if (parent_)
        {
            anchorRef_.parentWidth = parent_->Width();
            anchorRef_.parentHeight = parent_->Height();
        }
        const Vec3 scale = GetVector("Scale", { 1, 1, 1 });
        anchorRef_.scaleX = scale.x;
        anchorRef_.scaleY = scale.y;
        if (!hasAddedRef_)
        {
            addedRef_ = anchorRef_;
            hasAddedRef_ = true;
        }
    }

    void Element::ApplyAnchors(float newWidth, float newHeight)
    {
        // FUN_921FA950: flag 0x10 on this element while every child is placed.
        const bool wasAnchoring = anchoring_;
        anchoring_ = true;
        for (auto& c : children_)
            AnchorChild(*c, newWidth, newHeight);
        anchoring_ = wasAnchoring;
    }

    void Element::AnchorChild(Element& c, float newWidth, float newHeight)
    {
        // FUN_921FA608 (Anchor, element +0xA4): 1 left, 2 top, 4 right, 8 bottom, 0x10 / 0x20 centre x / y, 0x40 /
        // 0x80 scale x / y (with both edges), 0x100 / 0x200 proportional x / y. Each axis starts from the reference.
        // A parent flagged 0x20 (noAnchorDelta_: FUN_921ED280, a progress bar's or slider's body) gives no size delta.
        const uint32_t a = uint32_t(c.GetInt("Anchor", 0));
        const AnchorRef& r = c.anchorRef_;
        const float dw = noAnchorDelta_ ? 0.0f : newWidth - r.parentWidth;
        const float dh = noAnchorDelta_ ? 0.0f : newHeight - r.parentHeight;
        Vec3 pos = r.pos;
        Vec3 scale = c.GetVector("Scale", { 1, 1, 1 });
        const Vec3 pivot = c.GetVector("Pivot", {});
        float w = newWidth, h = newHeight;
        if ((a & 5) == 5)
        {
            if (!(a & 0x40))
                w = scale.x != 0.0f ? dw / scale.x + r.width : 0.0f; // stretched (in its own scale)
            else
            {
                // Scaled about its pivot to (ref width x ref scale + delta), keeping its own width.
                float s2 = 0.0f;
                if (r.width != 0.0f)
                {
                    const float t = r.scaleX * r.width;
                    s2 = (t + dw) / t * r.scaleX;
                }
                scale.x = s2;
                w = r.width;
                if (pivot.x != 0.0f)
                    pos.x = (pivot.x * s2 - pivot.x) + pos.x;
            }
        }
        else if (a & 0x100)
        {
            if (r.parentWidth != r.width || (a & 0x40))
            {
                const float k = r.parentWidth != 0.0f ? newWidth / r.parentWidth : 0.0f;
                pos.x = r.pos.x * k;
                if (!(a & 0x40))
                    w = r.width * k;
                else
                {
                    scale.x = r.scaleX * k;
                    w = r.width;
                }
            }
        }
        else if (a & 4)
        {
            pos.x += dw;
            w = r.width;
        }
        else
        {
            w = r.width;
            if (a & 0x10)
                pos.x += dw * 0.5f;
        }
        if ((a & 10) == 10)
        {
            if (!(a & 0x80))
                h = scale.y != 0.0f ? dh / scale.y + r.height : 0.0f;
            else
            {
                float s2 = 0.0f;
                if (r.height != 0.0f)
                {
                    const float t = r.scaleY * r.height;
                    s2 = (t + dh) / t * r.scaleY;
                }
                scale.y = s2;
                h = r.height;
                if (pivot.y != 0.0f)
                    pos.y = (pivot.y * s2 - pivot.y) + pos.y;
            }
        }
        else if (a & 0x200)
        {
            if (r.parentHeight != r.height || (a & 0x80))
            {
                const float k = r.parentHeight != 0.0f ? newHeight / r.parentHeight : 0.0f;
                pos.y = r.pos.y * k;
                if (!(a & 0x80))
                    h = r.height * k;
                else
                {
                    scale.y = r.scaleY * k;
                    h = r.height;
                }
            }
        }
        else if (a & 8)
        {
            pos.y += dh;
            h = r.height;
        }
        else
        {
            h = r.height;
            if (a & 0x20)
                pos.y += dh * 0.5f;
        }
        // The child flagged 0x10: position (FUN_921FA2C0), size (FUN_921F66E0), scale (FUN_921EF438, all axes).
        c.anchoring_ = true;
        c.SetVector("Position", pos);
        c.SetSize(w, h);
        c.SetVector("Scale", scale);
        c.anchoring_ = false;
    }

    // ---- XuiGridPanel (17559 dash.xex's XUI, statically linked; base 0x92000000) ----
    // Class registration FUN_921D9310 (proc FUN_9220F4A8), properties FUN_921D6B18 (Columns, Rows, CellSpacing,
    // Param0-3); a child's cell is XuiElement's Column / Row / ColumnSpan / RowSpan (bytes +0xA8..+0xAB, spans default
    // 1). Laid out on message 0xBBB (FUN_9220F2E0) by XUI's layout pass (FUN_921EF6A0: dirty children first) when the
    // layout is invalid: the panel created or a child added, Rows / Columns / CellSpacing / Param<n> or the panel's
    // size changed, a child's cell changed. A text change does not invalidate it (no path found from the text setters
    // or XuiControlSetText to export_10107). A child's Show change does: XuiElement's 0x12 (sub_921FFE48) sends 0xBBA
    // to its parent when the show bit changes (sub_921EFAF0), which the grid answers with export_10107. The grid never reads LayoutFloat /
    // LayoutLineBreak (XuiFlowPanel's), nor its children's Anchor.
    // TODO: XuiFlowPanel (FUN_9220DF18, proc FUN_9220E210) is not laid out: its children keep their own places.

    bool Element::ParseGridEntries(const std::u16string& s, std::vector<GridEntry>& out)
    {
        // FUN_9220E4E8: entries separated by ',' (FUN_9220E2E0 each); any bad entry rejects the whole string.
        out.clear();
        std::vector<GridEntry> entries;
        size_t p = 0;
        auto at = [&](size_t i) { return i < s.size() ? s[i] : char16_t(0); };
        // wcstoul(p, &end, 10) (FUN_9281C0F0): white space, a sign, decimal digits; end == p when none.
        auto number = [&](size_t from, size_t& end) {
            size_t i = from;
            while (at(i) == u' ' || (at(i) >= u'\t' && at(i) <= u'\r'))
                i++;
            bool negative = false;
            if (at(i) == u'+' || at(i) == u'-')
                negative = at(i++) == u'-';
            const size_t digits = i;
            uint32_t n = 0;
            while (at(i) >= u'0' && at(i) <= u'9')
                n = n * 10 + uint32_t(at(i++) - u'0');
            end = i == digits ? from : i;
            return negative ? uint32_t(0) - n : n;
        };
        while (at(p) != 0)
        {
            GridEntry e;
            while (at(p) == u' ')
                p++;
            const char16_t c = at(p);
            if (c == 0)
                return false;
            if (c == u'*') // star: shares out what is left
            {
                e.type = 3;
                p++;
            }
            else if (c == u'+') // grows to its measured children (fixed 0)
            {
                e.type = 1;
                e.flags = 1;
                p++;
            }
            else
            {
                size_t end;
                if (c == u'$') // $0..$3: the value of Param0..Param3
                {
                    e.param = number(p + 1, end);
                    if (end == p + 1 || e.param >= 4)
                        return false;
                    e.flags = 8;
                }
                else
                {
                    e.value = float(number(p, end));
                    if (end == p)
                        return false;
                }
                p = end;
                e.type = 1;
                if (at(p) == u'%')
                {
                    e.type = 2;
                    p++;
                }
                if (at(p) == u'+')
                {
                    e.flags |= 1;
                    p++;
                }
                else if (at(p) == u'-')
                {
                    e.flags |= 2;
                    p++;
                }
                if (at(p) == u'!')
                {
                    e.flags |= 4;
                    p++;
                }
            }
            while (at(p) == u' ')
                p++;
            if (at(p) == u',')
                p++;
            else if (at(p) != 0)
                return false;
            entries.push_back(e);
        }
        out = std::move(entries);
        return true;
    }

    void Element::NotifyParentLayout()
    {
        // TODO: XuiFlowPanel's own layout is not modelled (its children keep their places): its answer changes
        // nothing here.
        if (parent_ && (parent_->grid_ || IsTouchClass(parent_->className_)))
            parent_->InvalidateLayout();
    }

    void Element::InvalidateLayout()
    {
        for (Element* e = this; e && !e->layoutDirty_; e = e->parent_)
            e->layoutDirty_ = true;
    }

    void Element::UpdateLayout(Assets& assets)
    {
        if (!layoutDirty_)
            return;
        for (auto& c : children_)
            c->UpdateLayout(assets);
        if (visual_)
            visual_->UpdateLayout(assets);
        if (grid_)
            LayoutGrid(assets);
        if (IsTouchClass(className_))
            LayoutTouch(assets);
        for (auto& c : children_)
            if (c->layoutDirty_)
                return;
        layoutDirty_ = false;
    }

    void Element::LayoutTouch(Assets& assets)
    {
        // XuiTouch's layout message 0xBBB (FUN_92214188; class FUN_92215CC8, proc FUN_92215A78) lays its content out
        // with FUN_9220DF18 from its scroll offset (+8 / +0xC) rounded, floor(offset + 0.5) (0x92003E40): every child
        // but its visual (FUN_921CD468 with DAT_929946C4) is measured (message 0x3D, FUN_9220DE48 -> FUN_9220DDD8)
        // and given that size (export_10165, XuiElementSetBounds), placed at the rounded offset plus the widths of
        // the shown children before it (XuiMessageGetShowstate, FUN_927A5E40), one row (export_10167).
        // TODO: a child with +0xB4 0x400000 (FUN_921DE478: a new row after it) or 0x40000 (placed against the right
        // edge), the even split (touch +4 bit 0x800, FUN_9220DD30), the clip flag (+0xB4 0x40000000), the content
        // size kept at +0x10 / +0x14 and the offset's clamp FUN_92212D48 (applied only with the touch's flags
        // 0x10000 / 0x20000, whose properties are not read; the hub's twist scrolls its grid to x 119 > 0, so its
        // touch does not clamp), and the scroll bars (FUN_92213160) are not modelled.
        const float x0 = std::floor(float(scrollX_ + 0.5f)), y0 = std::floor(float(scrollY_ + 0.5f));
        float x = 0;
        for (auto& c : children_)
        {
            if (IsVisualClass(c->className_))
                continue;
            float w = 0, h = 0;
            c->Measure(assets, w, h);
            c->SetSize(w, h);
            const Vec3 p = c->GetVector("Position", {});
            c->SetVector("Position", { float(x0 + x), y0, p.z });
            if (c->Shown())
                x = float(x + w);
        }
    }

    void Element::LayoutNow(Assets& assets)
    {
        // export_11577 -> FUN_921EF6A0: the element's dirty subtree laid out (its visual is one of its children in
        // XUI; here it is kept apart, so it is laid out first).
        if (visual_)
            visual_->UpdateLayout(assets);
        UpdateLayout(assets);
    }

    // ---- XuiTouch (class FUN_92215CC8, proc FUN_92215A78) ----

    void Element::SetScrollOffset(float x, float y)
    {
        // export_10462 -> FUN_92213908: the offset (+8 / +0xC) and the target (+0x30 / +0x34) both set, the clamp
        // FUN_92212D48 (see LayoutTouch), the layout invalidated (export_10107); no scrolling animation follows as
        // the offset is the target.
        scrollX_ = scrollTargetX_ = x;
        scrollY_ = scrollTargetY_ = y;
        InvalidateLayout();
    }

    void Element::ScrollToOffset(float x, float y)
    {
        // export_10455 -> FUN_922139F8: the touch laid out first (export_11577), the target set (+0x30 / +0x34), the
        // clamp FUN_92212D48; a target that differs from the offset starts the scroll (FUN_922126E0, the layout
        // invalidated, FUN_92212C18(touch, 4): the touch's state 4).
        // TODO: the scroll's animation (state 4: its timing, FUN_922126E0 and the touch's timer, not read): the
        // offset goes to the target at once here.
        if (assets_)
            LayoutNow(*assets_);
        scrollTargetX_ = x;
        scrollTargetY_ = y;
        if (scrollX_ != scrollTargetX_ || scrollY_ != scrollTargetY_)
        {
            scrollX_ = scrollTargetX_;
            scrollY_ = scrollTargetY_;
            InvalidateLayout();
        }
    }

    // ---- XuiTwist (class FUN_921D93D0: Wrap +0x24 bit 1, Center bit 2; proc FUN_922109E8) ----

    bool Element::LayoutTwist(Assets& assets, Element& twist, const std::vector<Element*>& slots, int selSlot,
                              int current, int count, int delta)
    {
        // FUN_9220FCD0. The twist's touch is its visual's "Touch" (FUN_92210578, export_10327).
        Element* touch = twist.FindInVisual("Touch");
        if (!touch)
            return false;
        const int n = int(slots.size());
        // FUN_9220F9A8(twist, slot, &p, size): the slot's position summed with its ancestors' up to the twist
        // (export_10166 / export_10157), less the Sel slot's own position when 0 < Sel < n; its width when asked
        // (FUN_923331C8). An index out of range gives 0.
        auto place = [&](int slot, float* width) {
            float x = 0;
            if (slot >= 0 && slot < n)
            {
                if (width)
                    *width = slots[size_t(slot)]->Width();
                for (const Element* e = slots[size_t(slot)]; e && e != &twist; e = e->parent_)
                    x = float(e->GetVector("Position", {}).x + x);
            }
            if (selSlot > 0 && selSlot < n)
                x = float(x - slots[size_t(selSlot)]->GetVector("Position", {}).x);
            return x;
        };
        if (!twist.GetBool("Center", false))
        {
            // Not centred: the touch's offset at once to the slot's place (export_10462).
            touch->SetScrollOffset(place(selSlot + delta, nullptr), 0.0f);
            return false;
        }
        twist.LayoutNow(assets); // export_11577(twist)
        const float W = twist.Width();
        const float half = float(W * 0.5f); // 0x92003E40
        bool again = false;
        int s = selSlot + delta;
        if (s < 0)
        {
            s = 0;
            again = true;
        }
        else if (n <= s)
        {
            s = n - 1;
            again = true;
        }
        float ws = 0;
        const float ps = place(s, &ws);
        const float c = -float(float(ws * 0.5f) - half); // the slot centred: W/2 - w/2
        const float shift = float(c - ps);
        int first = selSlot - current; // the slot showing item 0
        const bool firstClamped = first < 0;
        if (firstClamped)
            first = 0;
        const float pf = place(first, nullptr);
        int last = selSlot - current + count - 1; // the slot showing the last item
        const bool lastClamped = n <= last;
        if (lastClamped)
            last = n - 1;
        float wl = 0;
        const float end = float(place(last, &wl) + wl);
        touch->SetScrollOffset(ps, 0.0f); // export_10462: the content stays where it is as Sel takes the item
        float target;
        if (0.0f < float(pf + shift) || float(end - pf) < W)
        {
            // Centring would leave room before the first item, or all items fit: the first item at the left.
            target = float(ps - pf);
            if (firstClamped)
            {
                again = true;
                twist.InvalidateLayout(); // export_10107
            }
        }
        else if (W <= float(end + shift))
            target = c; // centred
        else
        {
            // Centring would leave room after the last item: the last item at the right.
            target = float(W - float(end - ps));
            if (lastClamped)
            {
                again = true;
                twist.InvalidateLayout();
            }
        }
        touch->ScrollToOffset(target, 0.0f); // export_10455
        return again;
    }

    // ---- XuiTransition (registered by FUN_921DA5B0 as "XuiTransition" 0x9200EAD0 on XuiElement, no properties;
    // its handler stub 0x921CB9F8 -> FUN_921FC3D8; its object made by FUN_921D97D0, 0x2C bytes: +4 action
    // (SetAction 0x921ED1C0), +8 type (SetType 0x921ED1A8), the saved state, +0x28 done) ----
    // The 17559 dash's legacy scenes (ControlPackLegacyControl, FUN_927AABD8) name the skin's LegacyTo / LegacyFrom ...
    // visuals as their TransTo / TransFrom / TransBackTo / TransBackFrom: XUI plays such a visual's first subtimeline
    // on the scene from an XuiTransition element that holds the scene for the transition's length.
    // TODO: the XuiTransition's own size: its constructor is not read; the recompiled trees show 60 x 30 (rsys2
    // xui_tree_3819 ... 3834, 4804 ... 4840), XuiElement's default here.

    namespace
    {
        std::vector<Element*>& Transitions()
        {
            static std::vector<Element*> t;
            return t;
        }
    }

    Element::~Element()
    {
        if (transition_)
            std::erase(Transitions(), this);
    }

    bool Element::StartVisualTransition(std::string_view visualName, int type, int action)
    {
        // FUN_921E6BB0 after XM_TRANSITION_START: a non-empty visual name found by __XuiVisualFind (0x921E5138; the
        // prefix from FUN_92205600, the scene's visual prefix) whose subtimeline count (+0x1C) is above 0.
        if (!assets_ || !parent_ || parent_->transition_ || visualName.empty())
            return false;
        std::string prefix;
        for (const Element* p = this; p && prefix.empty(); p = p->parent_)
            prefix = p->GetString("VisualPrefix");
        const Node* v = nullptr;
        const Scene* skin = nullptr;
        std::string skinBase;
        bool found = !prefix.empty() && assets_->FindVisual(prefix + std::string(visualName), v, skin, skinBase,
                                                            scene_, basePackage_);
        if (!found)
            found = assets_->FindVisual(visualName, v, skin, skinBase, scene_, basePackage_);
        if (!found || !v || v->timelines.empty())
            return false;
        // XuiCreateObject("XuiTransition"), SetType, SetAction.
        std::unique_ptr<Element> t(new Element());
        t->className_ = "XuiTransition";
        t->assets_ = assets_;
        t->transition_ = std::make_unique<TransitionState>();
        TransitionState& st = *t->transition_;
        st.type = type;
        st.action = action;
        // The timeline FUN_921E52C0 builds: the visual's FIRST subtimeline (+0x20), aimed at the scene itself (the
        // subtimeline's own target, the visual's "box", is not looked at).
        st.node.className = "XuiTransition";
        st.node.timelines.push_back(v->timelines.front());
        st.node.timelines.front().target = id_;
        const Timeline& tl = st.node.timelines.front();
        // CollectState (0x921F7718), not for action destroy: the scene's pivot and the current value of each property
        // the subtimeline animates.
        if (action != 2)
        {
            st.collected = true;
            for (const Track& track : tl.tracks)
            {
                if (!track.def || track.name.find('.') != std::string::npos)
                    continue; // TODO: nested properties (Fill.FillColor ...) are not saved
                TransitionState::Saved s;
                s.track = track;
                if (const Value* cur = Get(track.name))
                {
                    s.had = true;
                    s.value = *cur;
                }
                st.saved.push_back(std::move(s));
            }
            if (const Value* p = Get("Pivot"))
            {
                st.hadPivot = true;
                st.pivot = *p;
            }
        }
        // The visual's Pivot (FUN_921E1758, its properties at +8), scaled by the scene's size over the visual's when
        // the visual's is above 0.01 (0x92010888): the scene's new pivot (export_10174). The Legacy visuals have none.
        if (const Value* vp = v->Find("Pivot"); vp && vp->type == Type::kVector)
        {
            const Value* vw = v->Find("Width");
            const Value* vh = v->Find("Height");
            const float visualW = vw && vw->type == Type::kFloat ? vw->f : 60.0f;
            const float visualH = vh && vh->type == Type::kFloat ? vh->f : 30.0f;
            Vec3 pivot = vp->v;
            if (0.01f < visualW)
                pivot.x = float(float(pivot.x / visualW) * Width());
            if (0.01f < visualH)
                pivot.y = float(float(pivot.y / visualH) * Height());
            SetVector("Pivot", pivot);
        }
        // Under the tree lock (no ParentChanged): the transition into the scene's parent right after the scene
        // (export_10160 / export_10162), the scene unlinked (export_10156) and made the transition's child
        // (export_10155).
        Element* parent = parent_;
        size_t index = 0;
        while (index < parent->children_.size() && parent->children_[index].get() != this)
            index++;
        Element* tr = parent->AdoptAt(std::move(t), index + 1);
        std::unique_ptr<Element> self = parent->Release(this);
        tr->Adopt(std::move(self));
        // The timeline attached to the transition element (export_10188) and played from 0 to its length (the last
        // key, export_10381) at 60 frames a second: export_10192(t, 0, 0, length, 1, 0). Its end sends XM 0x0F to
        // the transition element, which then goes (FinishTransitions); played here without the loop (bLoop 1 only
        // matters past that end).
        tr->node_ = &tr->transition_->node;
        tr->PlayFrames(0, -1, false, false);
        Transitions().push_back(tr);
        sceneTransitionFlags |= 2;
        return true;
    }

    void Element::ReapplyTransitionState(Element& scene)
    {
        // ReapplyState (0x921F7928): the saved values and the pivot back on the scene.
        TransitionState& st = *transition_;
        if (!st.collected)
            return;
        for (const TransitionState::Saved& s : st.saved)
        {
            if (s.had)
                scene.ApplyTrack(scene, s.track, s.value);
            else
                scene.props_.erase(s.track.name); // the property's default again
        }
        if (st.hadPivot)
            scene.Set("Pivot", st.pivot);
        else
            scene.props_.erase("Pivot");
    }

    void Element::FinishTransitions(const std::function<bool(Element& scene)>& dependentsDone,
                                    const std::function<void(Element& scene, int type, int action)>& ended)
    {
        const std::vector<Element*> all = Transitions();
        for (Element* t : all)
        {
            if (std::find(Transitions().begin(), Transitions().end(), t) == Transitions().end())
                continue; // destroyed by an earlier one's end
            TransitionState& st = *t->transition_;
            if (st.done || t->playing_)
                continue;
            // FUN_921FC3D8 on XM 0x0F (the timeline's end) for this element: with a parent and a child, done = 1.
            Element* parent = t->parent_;
            Element* scene = t->children_.empty() ? nullptr : t->children_.front().get();
            if (!parent || !scene)
                continue;
            st.done = true;
            if ((scene->sceneTransitionFlags & 1) || st.action == 0)
            {
                // XuiLockTree: the scene unlinked and inserted again right after the transition element, its state
                // reapplied.
                std::unique_ptr<Element> owned = t->Release(scene);
                size_t index = 0;
                while (index < parent->children_.size() && parent->children_[index].get() != t)
                    index++;
                parent->AdoptAt(std::move(owned), index + 1);
                t->ReapplyTransitionState(*scene);
            }
            const uint32_t flags = scene->sceneTransitionFlags;
            scene->sceneTransitionFlags = flags & ~2u;
            // FUN_921F0940: the flags' low bits clear and the scene's transition dependents done.
            if ((flags & 0x40) && (scene->sceneTransitionFlags & 3) == 0 && (!dependentsDone || dependentsDone(*scene)))
            {
                t->ReapplyTransitionState(*scene);
                if (ended)
                    ended(*scene, st.type, st.action); // FUN_921E56F8 (the scene may be gone after it)
            }
            // export_10029: the transition element destroyed, with what it still holds.
            if (Element* p = t->parent_)
                p->Release(t);
        }
    }

    void Element::LayoutGrid(Assets& assets)
    {
        GridLayout& g = *grid_;
        g.contentWidth = g.contentHeight = 0;
        const float width = Width(), height = Height();
        SizeGridAxis(assets, g.cols, width, 0);
        SizeGridAxis(assets, g.rows, height, 1);
        PlaceGridChildren(width, height);
        // Rows with measured children are sized again once the children have their widths (wrapped text).
        if (g.measuredRows)
        {
            SizeGridAxis(assets, g.rows, height, 1);
            PlaceGridChildren(width, height);
        }
    }

    float Element::SizeGridAxis(Assets& assets, std::vector<GridEntry>& entries, float extent, int axis)
    {
        const float spacing = GetFloat("CellSpacing", 0.0f);
        const size_t n = entries.size();
        float avail = extent;
        if (n != 0)
            avail = -float(double(n - 1) * double(spacing) - double(extent));
        uint32_t stars = 0;
        float sum = 0;
        for (size_t i = 0; i < n; i++)
        {
            GridEntry& e = entries[i];
            float v = e.value;
            if ((e.flags & 8) && e.param < 4)
            {
                static const char* const kParams[] = { "Param0", "Param1", "Param2", "Param3" };
                v = GetFloat(kParams[e.param], 0.0f);
            }
            if (e.type == 1)
                e.size = v;
            else if (e.type == 2)
                e.size = float(float(v * avail) * 0.01f); // 0x92010888
            else if (e.type == 3)
            {
                e.size = 0;
                stars++;
            }
            if (e.flags & 3)
            {
                // FUN_9220EA78: the largest measure of the shown children (not visuals) in this cell spanning one.
                float m = 0;
                for (auto& c : children_)
                {
                    if (IsVisualClass(c->className_) || !c->Shown())
                        continue;
                    const int64_t index = c->GetInt(axis == 0 ? "Column" : "Row", 0);
                    const int64_t span = c->GetInt(axis == 0 ? "ColumnSpan" : "RowSpan", 1);
                    if (index != int64_t(i) || span >= 2)
                        continue;
                    float w = 0, h = 0;
                    c->Measure(assets, w, h);
                    const float value = axis == 0 ? w : h;
                    if (m <= value)
                        m = value;
                }
                if ((e.flags & 1) && e.size <= m)
                    e.size = m;
                if ((e.flags & 2) && m <= e.size)
                    e.size = m;
                if (axis != 0)
                    grid_->measuredRows = true;
            }
            sum = float(sum + e.size);
        }
        if (stars != 0 && sum < avail)
            for (GridEntry& e : entries)
                if (e.type == 3)
                    e.size = float(avail - sum) / float(stars);
        // Leading '!' entries are scrolled out: offsets start that far before 0.
        float hidden = 0;
        for (size_t i = 0; i < n && (entries[i].flags & 4); i++)
            hidden = float(entries[i].size + hidden);
        float pos = 0;
        for (GridEntry& e : entries)
        {
            e.offset = float(pos - hidden);
            pos = float(float(e.size + spacing) + pos);
        }
        return avail;
    }

    void Element::PlaceGridChildren(float width, float height)
    {
        GridLayout& g = *grid_;
        const uint32_t nr = uint32_t(g.rows.size()), nc = uint32_t(g.cols.size());
        for (auto& c : children_)
        {
            if (IsVisualClass(c->className_) || !c->Shown())
                continue;
            if (nr == 0 || nc == 0)
            {
                c->SetPosition(0, 0);
                c->SetSize(width, height);
                continue;
            }
            // Position at the cell, size = the spanned cells (no spacing added inside a span): stretched to it.
            uint32_t col = uint32_t(c->GetInt("Column", 0)) & 0xFF, row = uint32_t(c->GetInt("Row", 0)) & 0xFF;
            uint32_t cs = uint32_t(c->GetInt("ColumnSpan", 1)) & 0xFF, rs = uint32_t(c->GetInt("RowSpan", 1)) & 0xFF;
            if (nc - 1 <= col)
                col = nc - 1;
            if (nr - 1 <= row)
                row = nr - 1;
            if (cs < 2)
                cs = 1;
            if (rs < 2)
                rs = 1;
            if (nc - col <= cs)
                cs = nc - col;
            if (nr - row <= rs)
                rs = nr - row;
            c->SetPosition(g.cols[col].offset, g.rows[row].offset);
            float w = 0, h = 0;
            for (uint32_t i = 0; i < cs; i++)
                w = float(g.cols[col + i].size + w);
            for (uint32_t i = 0; i < rs; i++)
                h = float(g.rows[row + i].size + h);
            c->SetSize(w, h);
        }
        // The content size: the end of the last entry not scrolled out ('!'), per axis.
        if (nr == 0 || nc == 0)
        {
            g.contentWidth = width;
            g.contentHeight = height;
            return;
        }
        for (size_t i = nc; i-- > 0;)
            if (!(g.cols[i].flags & 4))
            {
                g.contentWidth = g.cols[i].size + g.cols[i].offset;
                break;
            }
        for (size_t i = nr; i-- > 0;)
            if (!(g.rows[i].flags & 4))
            {
                g.contentHeight = g.rows[i].size + g.rows[i].offset;
                break;
            }
    }

    void Element::Measure(Assets& assets, float& width, float& height)
    {
        // Message 0x3D (FUN_9220DDD8); a class that does not answer it measures 0 x 0.
        width = height = 0;
        if (className_ == "XuiText" || className_ == "XuiTextPresenter")
        {
            // FUN_921F2858 / FUN_921F20E8 -> FUN_921E0BE0 -> XuiMeasureText (0x922290D8, FUN_92228DF8): the text laid
            // out in the element's width: height lines x line spacing + 1; width the widest line with NO_WORDWRAP
            // (0x10), else the element's own. No text: the rectangle comes back empty.
            const uint32_t style = uint32_t(GetInt("TextStyle", 0));
            const std::u16string text = PresentedText();
            if (text.empty())
            {
                width = (style & 0x10) ? 0.0f : Width();
                return;
            }
            const std::string typeface = GetString("Font");
            Font& font = assets.TypefaceFont(typeface);
            const float pixelsPerEm = GetFloat("PointSize", 14.0f) * 96.0f / 72.0f * GetFloat("TextScale", 1.0f);
            const int lineHeight = int(std::ceil(font.LineHeight(pixelsPerEm, (style & 4) != 0)));
            const int lineAdjust = int(GetInt("LineSpacingAdjust", 0));
            const int spacing = lineAdjust < -lineHeight ? 0 : lineHeight + lineAdjust; // CalculateLineSpacing
            std::vector<TextLine> lines = BreakLines(assets, text, style, int(Width()), pixelsPerEm);
            // FUN_92227E98: when GetLine (FUN_922277F8) reports a line cut short, the width
            // becomes that line's first span (FUN_92227280: to the line's end with NO_WORDWRAP, else to its first
            // break) and the text is measured again: a no-wrap presenter of width 0 in a measured grid column (the
            // mini gamercard's Gamerscore) measures its whole text. TODO: the wrapping case (its first break is
            // FUN_92224550's rule, not read in full) is left as it was.
            // That flag is GetLine's "cut" output (its last argument), set whenever NO_WORDWRAP cuts a line short
            // (FUN_922277F8's no-wrap paths), not only when the first character does not fit: the measure is redone
            // in the first cut line's span until no line is cut (a gamertag presenter in a "210-" grid column
            // measures its whole name, not the part that fit its previous width).
            for (int pass = 0; (style & 0x10) && pass < 8; pass++)
            {
                const TextLine* cut = nullptr;
                for (const TextLine& line : lines)
                    if (line.truncated && line.start < text.size())
                    {
                        cut = &line;
                        break;
                    }
                if (!cut)
                    break;
                const std::string face = GetString("Font");
                int span = 0;
                for (size_t i = cut->start; i < text.size() && text[i] != u'\r' && text[i] != u'\n'; i++)
                {
                    Font& f = assets.FontFor(face, text[i]);
                    span += f.PixelAdvance(f.GlyphIndex(text[i]), pixelsPerEm, (style & 4) != 0);
                }
                lines = BreakLines(assets, text, style, span, pixelsPerEm);
            }
            int widest = 0;
            for (const TextLine& line : lines)
                widest = std::max(widest, line.width);
            height = float(int(lines.size()) * spacing + 1);
            width = (style & 0x10) ? float(widest) : Width();
        }
        else if (className_ == "XuiImage" || className_ == "XuiImagePresenter")
        {
            // FUN_921F8E28 / FUN_921F8C18 -> FUN_921ED630: with SizeMode 0 or bit 1 / 2 set, the loaded texture's
            // size; no texture: 0 x 0. Another SizeMode leaves 0x3D unanswered, so XuiElement's base proc
            // (FUN_921FFE48) answers it with the element's own width and height (the party slot's 24 x 27 LeaderIcon,
            // SizeMode 8, in its "24-" grid column).
            const uint32_t sizeMode = uint32_t(GetInt("SizeMode", 0));
            if (sizeMode != 0 && !(sizeMode & 3))
            {
                width = Width();
                height = Height();
                return;
            }
            const Image* picture = image;
            if (className_ == "XuiImage")
            {
                const std::string path = GetString("ImagePath");
                if (!picture && !path.empty() && !EndsWithXur(path))
                    picture = assets.LoadImage(path, basePackage_);
            }
            else if (Element* control = Control())
            {
                const int64_t association = GetInt("DataAssociation", 0);
                if (association > 0 && association < kDataSlots)
                    picture = control->dataImage[association] ? control->dataImage[association] : picture;
                else if (control->image)
                    picture = control->image;
                else if (!control->imagePath.empty())
                    picture = assets.LoadImage(control->imagePath, control->imageBase);
            }
            if (picture)
            {
                width = float(picture->width);
                height = float(picture->height);
            }
        }
        else if (grid_)
        {
            // FUN_9220F4A8: its own layout first (export_11577), then its content size.
            UpdateLayout(assets);
            width = grid_->contentWidth;
            height = grid_->contentHeight;
        }
        else if (className_ == "XuiHtmlElement" || className_ == "XuiHtmlPresenter")
            MeasureHtml(assets, width, height); // html.cpp (FUN_92245428)
        else if (className_ == "XuiHtmlControl" && [&] {
                     // XuiHtmlControl's handler (FUN_9223D078) sends 0x3D on to the element it holds at +0xC
                     // (0x9223D19C: XuiSendMessage, FUN_921D3078) when it has one. INFER: that element is its
                     // visual's XuiHtmlPresenter (the one that draws its text), the first depth first.
                     std::function<Element*(Element*)> first = [&](Element* e) -> Element* {
                         if (e->className_ == "XuiHtmlPresenter")
                             return e;
                         for (auto& c : e->children_)
                             if (Element* r = first(c.get()))
                                 return r;
                         return nullptr;
                     };
                     Element* presenter = visual_ ? first(visual_.get()) : nullptr;
                     if (!presenter)
                         return false;
                     presenter->Measure(assets, width, height);
                     return true;
                 }())
        {
        }
        else if ((IsControlClass(className_) && GetBool("SizeToText", false)) || className_ == "XuiLabel")
        {
            // XuiLabel answers 0x3D itself (FUN_921F7A90 -> FUN_921F2A20) with the same FUN_921F0168, whatever its
            // SizeToText, keeping the result until its size or text changes (messages 9 / 0x10 / 0x7E0 clear it): a
            // label with no Height in an auto ("30-") grid row measures its text (the game page's "Arcade Game").
            // FUN_921F0168's second argument (the label's +4) limits the text to that many lines; 0 = all: TODO, the
            // label field it holds is not read, all lines are measured. INFER: a label whose visual has no
            // XuiTextPresenter leaves 0x3D unanswered and XuiElement's base proc answers its own size.
            // A control with SizeToText (+0x14 0x100) answers 0x3D in FUN_921FB618 -> FUN_921F0168: its own size,
            // except that the visual's first XuiTextPresenter (the visual itself, else depth first in child order,
            // FUN_921ECBC8 with DAT_929946E4) measures its text (FUN_921E0BE0): the height becomes the text's plus
            // the presenter's y, and with NO_WORDWRAP (0x10) the width the text's plus the presenter's x.
            width = Width();
            height = Height();
            std::function<Element*(Element*)> first = [&](Element* e) -> Element* {
                if (e->className_ == "XuiTextPresenter")
                    return e;
                for (auto& c : e->children_)
                    if (Element* r = first(c.get()))
                        return r;
                return nullptr;
            };
            if (Element* presenter = visual_ ? first(visual_.get()) : nullptr)
            {
                float w = 0, h = 0;
                presenter->Measure(assets, w, h);
                const Vec3 p = presenter->GetVector("Position", {});
                height = h + p.y;
                if (uint32_t(presenter->GetInt("TextStyle", 0)) & 0x10)
                    width = w + p.x;
            }
        }
        // TODO: classes that answer 0x3D in their own way are measured 0 x 0 here: XuiList (FUN_9220B608 ->
        // FUN_92206AD8), XuiFlowPanel (FUN_9220E210).
        else if (className_ != "XuiList" && className_ != "XuiFlowPanel")
        {
            // Every other class: XuiElement's own proc (FUN_921FFE48, the base of every class) answers 0x3D with the
            // element's width and height (+0x1C / +0x20) and marks it handled; XuiControl (FUN_921FB618) passes it on
            // without SizeToText, XuiScene (FUN_921FE690) does not answer it. So a scene in a "148-" grid column
            // measures 148 (GameOverviewChannelLayout's action tiles), not 0.
            width = Width();
            height = Height();
        }
    }

    // ---- Visual states ----

    void Element::StartVisual()
    {
        // XuiControl (FUN_921FB618): on XM_RENDER (0, sent by FUN_921FA210 to each shown child with opacity above 0
        // as its parent draws) or XM 0x29, with flag 4 clear, message 9: the visual is made (FUN_921F0508 sets flag
        // 4) and XuiMessagePlayVisual (0x7D6) plays the control's state: FUN_921F0EE8, not pressed, to the base
        // handler FUN_921ECDD0: focused (export_10200) Focus, else Normal; Disable forms when not enabled (flag 1);
        // a checked control's Check forms (FUN_921F0EE8's own branch). Hover forms need the pointer (FUN_921ECCA0).
        // A state played by code first counts as started: the console's code plays states on made visuals.
        if (!visual_ && visualDiscarded_)
            RemakeVisual(); // a discarded visual (DiscardResources): flag 4 clear, made again here
        if (!visual_ || visualStarted_)
            return;
        // XuiProgressBarElement (FUN_921F3090) answers message 9 itself (FUN_921F7D30): its body at the value's frame,
        // no state range (the recompiled trees: the DashCursor's Cursor and the NUI tips' WaveProgressBar visuals on
        // their autoplay, not Normal..EndNormal). TODO: its 0x7D6 handling is not read.
        if (IsProgressBarClass(className_))
        {
            visualStarted_ = true;
            BodyNoAnchorDelta("ProgressBody");
            ApplyProgress();
            return;
        }
        // XuiSliderElement's message 9 (FUN_921FDBC0) is handled too: its SliderBody at the value (FUN_921F3220).
        if (IsSliderClass(className_))
        {
            visualStarted_ = true;
            BodyNoAnchorDelta("SliderBody");
            ApplySlider();
            return;
        }
        PlayVisualState(focused ? (enabled ? "Focus" : "FocusDisable") : (enabled ? "Normal" : "NormalDisable"));
    }

    void Element::InitResources()
    {
        StartVisual();
        if (visual_)
            visual_->InitResources();
        for (auto& c : children_)
            c->InitResources();
        if (imageScene_)
            imageScene_->InitResources(); // the image's scene is its child in XUI's tree (MakeImageScene)
    }

    // An XuiImage whose ImagePath is a scene: the whole file made, its root XuiCanvas kept, as the 17559 dash's tree
    // shows it (the recompiled build's dumps: Aura / DashCursor -> XuiCanvas -> AuraScene / DashCursorScene, the
    // scene a child of the image, so XM 0x29 broadcasts reach its controls). Made when the image is built (its
    // ImagePath set while the tree loads) or else first drawn. TODO: the XUI code that loads a .xur ImagePath is not
    // read.
    void Element::MakeImageScene(Assets& assets)
    {
        if (imageSceneTried_ || className_ != "XuiImage")
            return;
        const std::string path = GetString("ImagePath");
        if (image || path.size() <= 4 || !EndsWithXur(path))
            return;
        imageSceneTried_ = true;
        std::string package;
        if (const Scene* scene = assets.LoadSceneAt(path, basePackage_, &package); scene &&
            !scene->Root().children.empty())
        {
            imageScene_ = Element::Create(assets, *scene, scene->Root(), package, nullptr);
            imageScene_->PlayLooping();
        }
    }

    void Element::PlayVisualState(std::string_view state)
    {
        if (!visual_)
            return;
        visualPlays_++;
        visualStarted_ = true;
        // XUI's visual state table (XuiControlPlayOptionalVisual, TU46 0x820AED84): each state's range and the state
        // played instead when the visual lacks it. KillFocus without its own range plays KillFocus..EndNormal, then
        // Normal.
        struct VisualState { std::string_view from, to; int fallback; };
        static constexpr VisualState kStates[] = {
            { "Normal", "EndNormal", -1 }, { "Focus", "EndFocus", 0 }, { "KillFocus", "EndNormal", 0 },
            { "NormalDisable", "EndNormalDisable", 0 }, { "FocusDisable", "EndFocusDisable", 1 },
            { "Press", "EndPress", 1 }, { "NormalPress", "EndNormalPress", 5 }, { "NormalCheck", "EndNormalCheck", 0 },
            { "FocusCheck", "EndFocusCheck", 7 }, { "NormalCheckDisable", "EndNormalCheckDisable", 7 },
            { "FocusCheckDisable", "EndFocusCheckDisable", 8 }, { "NormalSel", "EndNormalSel", 0 },
            { "NormalSelCheck", "EndNormalSelCheck", 11 }, { "NormalSelDisable", "EndNormalSelDisable", 11 },
            { "NormalSelCheckDisable", "EndNormalSelCheckDisable", 13 }, { "ScrollMore", "EndScrollMore", 0 },
            { "Scrolling", "EndScrolling", 15 }, { "ScrollMoreDisable", "EndScrollMoreDisable", 15 },
            { "InitFocus", "EndInitFocus", 1 }, { "InitFocusDisable", "EndInitFocusDisable", 4 },
            { "InitFocusCheck", "EndInitFocusCheck", 8 }, { "InitFocusCheckDisable", "EndInitFocusCheckDisable", 10 },
            { "PressDisable", "EndPressDisable", 6 }, { "KillFocus", "EndKillFocus", 2 } };
        // A checked item's states (KillFocus has no Check form: it ends on NormalCheck).
        static constexpr std::pair<std::string_view, std::string_view> kChecked[] = {
            { "Normal", "NormalCheck" }, { "Focus", "FocusCheck" }, { "KillFocus", "NormalCheck" },
            { "NormalDisable", "NormalCheckDisable" }, { "FocusDisable", "FocusCheckDisable" },
            { "InitFocus", "InitFocusCheck" }, { "InitFocusDisable", "InitFocusCheckDisable" } };
        if (checked)
            for (const auto& [plain, check] : kChecked)
                if (state == plain)
                {
                    state = check;
                    break;
                }
        int index = -1;
        for (int i = 0; i < int(std::size(kStates)); i++)
            if (kStates[i].from == state && kStates[i].to.substr(3) == state)
                index = i;
        for (int guard = 0; index >= 0 && guard < 8; guard++)
        {
            const VisualState& v = kStates[index];
            if (visual_->FindNamedFrame(v.from) >= 0 && visual_->FindNamedFrame(v.to) >= 0)
            {
                visual_->PlayNamed(v.from, v.to, true, true); // RangeEx(..., bLoop 1): 0x921E25B4
                return;
            }
            index = v.fallback;
        }
    }

    // ---- Timelines ----

    int Element::FindNamedFrame(std::string_view name) const
    {
        if (!node_)
            return -1;
        for (const NamedFrame& f : node_->namedFrames)
            if (f.name == name)
                return int(f.frame);
        return -1;
    }

    bool Element::PlayNamed(std::string_view from, std::string_view to, bool recurse, bool loop)
    {
        const int start = FindNamedFrame(from);
        const int end = to.empty() ? -1 : FindNamedFrame(to);
        bool any = false;
        if (start >= 0)
        {
            loop_ = false;
            frame_ = float(start);
            stopFrame_ = end;
            rangeStart_ = start;
            consoleSynced_ = false;
            rangeLoop_ = loop && end >= 0;
            playing_ = true;
            held_ = false;
            // A state frame (a named frame with a stop command, gamercard.xur's Online / Offline) played on its own
            // is shown and stays: its stop holds the timeline there.
            if (from == to)
                for (const NamedFrame& f : node_->namedFrames)
                    if (f.name == from && f.command == Command::kStop)
                        playing_ = false;
            Sample();
            any = true;
        }
        // XuiElement::PlayTimeline's recursion (FUN_921EF998): every child but those of class XuiVisual (a control's
        // visual, DAT_929946C4 registered by FUN_921D8300; ours is visual_, outside children_), controls and scenes
        // included, unless the element disables timeline recursion (+0xB4 0x80 DisableTimelineRecursion; 8 is
        // export_10194's code-only flag, not modelled).
        if (recurse && !GetBool("DisableTimelineRecursion", false))
            for (auto& c : children_)
                if (!IsVisualClass(c->className_))
                    any |= c->PlayNamed(from, to, true, loop);
        return any;
    }

    void Element::AutoplayTree()
    {
        // FUN_921E6828 gives an element a timeline when its node has subtimelines or named frames (0x921E6A3C) and,
        // autoplaying, plays it XUITimeline_Play(t, 0, 0, -1, 1, 1). The end -1 is the animation length (+0x34, the
        // longest subtimeline, XUITimeline_UpdateAnimLength 0x921EA688; named frames do not count): a timeline whose
        // subtimelines end at 0 (or that has none) is advanced by nothing (export_10384 0x921EA9A8: an end within
        // 0.0001 of the start zeroes the step), so it stays running at frame 0 and never reaches its later named frames
        // (17559's NUI tips wave_Progress: Normal 0 / EndNormal 120, its tracks all on ProgressBody's node).
        if (node_ && (!node_->timelines.empty() || !node_->namedFrames.empty()))
        {
            frame_ = 0;
            stopFrame_ = -1;
            playing_ = true;
            held_ = LastKeyFrame() <= 0;
            loop_ = true;
            for (const NamedFrame& f : node_->namedFrames)
                if (f.frame == 0 && f.command == Command::kStop)
                    playing_ = false;
            Sample();
        }
        for (auto& c : children_)
            c->AutoplayTree();
    }

    void Element::PlayLooping()
    {
        if (node_ && !node_->timelines.empty())
        {
            frame_ = 0;
            stopFrame_ = -1;
            playing_ = true;
            held_ = false;
            loop_ = true;
            // A stop command on frame 0 (a scene's Default / Normal state) holds it there.
            for (const NamedFrame& f : node_->namedFrames)
                if (f.frame == 0 && f.command == Command::kStop)
                    playing_ = false;
            Sample();
        }
        // Controls (other than scenes) play their visual states, except visuals that have none (pure animations: the Blades
        // background control's BG_animation).
        for (auto& c : children_)
            if (!IsControlClass(c->className_) || IsSceneClass(c->className_))
                c->PlayLooping();
            else if (c->visual_ && c->visual_->node_ && c->visual_->node_->namedFrames.empty())
                c->visual_->PlayLooping();
        if (visual_ && visual_->node_ && visual_->node_->namedFrames.empty())
            visual_->PlayLooping();
    }

    void Element::PlayFrames(int start, int end, bool recurse, bool loop)
    {
        if (node_ && (!node_->timelines.empty() || !node_->namedFrames.empty()))
        {
            const int stop = end < 0 ? LastKeyFrame() : end;
            loop_ = false;
            frame_ = float(start);
            stopFrame_ = stop;
            rangeStart_ = start;
            consoleSynced_ = false;
            rangeLoop_ = loop;
            playing_ = true;
            held_ = stop == start;
            Sample();
        }
        if (recurse && !GetBool("DisableTimelineRecursion", false)) // FUN_921EF998, as PlayNamed
            for (auto& c : children_)
                if (!IsVisualClass(c->className_))
                    c->PlayFrames(start, end, true, loop);
    }

    void Element::ShowFrame(int frame)
    {
        held_ = false;
        loop_ = false;
        frame_ = float(frame);
        stopFrame_ = -1;
        playing_ = false;
        Sample();
    }

    int Element::LastKeyFrame() const
    {
        int last = 0;
        if (node_)
            for (const Timeline& t : node_->timelines)
                for (const KeyFrame& k : t.keys)
                    last = std::max(last, int(k.frame));
        return last;
    }

    void Element::SetProgressValue(int value)
    {
        const int lo = int(GetInt("RangeMin", 0)), hi = int(GetInt("RangeMax", 100));
        value = std::clamp(value, std::min(lo, hi), std::max(lo, hi));
        Value v{ Type::kInteger };
        v.i = value;
        Set("Value", v);
        ApplyProgress();
    }

    void Element::SetSliderValue(int value)
    {
        // FUN_921F7EC8 (XuiSliderSetValue): clamped to the range (+0x10 .. +0x14), kept (+0x18), the body placed.
        const int lo = int(GetInt("RangeMin", 0)), hi = int(GetInt("RangeMax", 100));
        value = std::clamp(value, std::min(lo, hi), std::max(lo, hi));
        Value v{ Type::kInteger };
        v.i = value;
        Set("Value", v);
        ApplySlider();
    }

    void Element::ApplySlider()
    {
        // FUN_921F3220: the visual's SliderBody (+4, found at message 9) held at start + (value - min) * (end - start)
        // / (max - min) of its state's range (FUN_921ED328 by the control's state: INFER "Normal" .. "EndNormal", the
        // focus / disabled ranges are not read), as XuiElementPlayTimeline(body, f, f, f, bLoop 1, bRecurse 0).
        // TODO: the thumb (0x92010CA0) and the decrease / increase buttons' states (FUN_921F31A0).
        Element* body = visual_ ? visual_->Find("SliderBody") : nullptr;
        if (!body)
            return;
        const int start = body->FindNamedFrame("Normal"), end = body->FindNamedFrame("EndNormal");
        if (start < 0 || end < 0)
            return;
        const int lo = int(GetInt("RangeMin", 0)), hi = int(GetInt("RangeMax", 100));
        const int value = int(GetInt("Value", 0));
        const int frame = hi == lo ? start : start + int(int64_t(value - lo) * (end - start) / (hi - lo));
        body->PlayFrames(frame, frame, false, true);
    }

    void Element::SetNoAnchorDeltaTree()
    {
        noAnchorDelta_ = true;
        for (auto& c : children_)
        {
            // The console makes the visual and sends it message 9 in one step (FUN_921FB618), so no setter has run on
            // the body's tree since AddChild recorded each child's reference. Ours exists earlier (its timelines
            // sampled, a width set recording a reference with the scale an anchor pass gave): the AddChild one again.
            // INFER: by the code as read the body's children then keep their authored size in a smaller control
            // (Guide.MP.Download's 274-wide Background in a 150-wide prgBar, past its panel), which neither the scene's
            // layout nor a console capture shows: a scale-anchored axis (0x40 / 0x80) is taken at the body's present
            // size (the reference's scale times body / reference parent), so the track and the fill shrink alike.
            // INFER, likewise: an axis stretched between both edges (no 0x40 / 0x80) takes the body's present size
            // (the reference's size times body / reference parent). prgbr_Memory's 20-tall BackgroundMain / Bar_mid
            // otherwise overflow the device selector's 13-tall XuiProgressBar1 to the row's bottom line; the console's
            // own Storage capture (Reference/Console Screenshots/storage) draws that visual inside its control.
            if (c->hasAddedRef_)
            {
                AnchorRef r = c->addedRef_;
                const uint32_t a = uint32_t(c->GetInt("Anchor", 0));
                if ((a & 0x40) && r.parentWidth > 0)
                    r.scaleX *= Width() / r.parentWidth;
                else if ((a & 5) == 5 && r.parentWidth > 0)
                    r.width *= Width() / r.parentWidth;
                if ((a & 0x80) && r.parentHeight > 0)
                    r.scaleY *= Height() / r.parentHeight;
                else if ((a & 10) == 10 && r.parentHeight > 0)
                    r.height *= Height() / r.parentHeight;
                r.parentWidth = Width();
                r.parentHeight = Height();
                c->anchorRef_ = r;
            }
            c->SetNoAnchorDeltaTree();
        }
    }

    // XuiProgressBarElement's message 9 (FUN_921F7D30) / XuiSliderElement's (FUN_921FDBC0): the visual's body found,
    // it and its tree flagged 0x20 (FUN_921ED280), then the control's bounds set to (width + 1, height) and back
    // (export_10165 twice): the visual and the body anchored again, the body's children with no delta.
    void Element::BodyNoAnchorDelta(const char* body)
    {
        Element* b = visual_ ? visual_->Find(body) : nullptr;
        if (!b)
            return;
        b->SetNoAnchorDeltaTree();
        const float w = Width(), h = Height();
        SetSize(w + 1.0f, h);
        SetSize(w, h);
    }

    void Element::ApplyProgress()
    {
        // XuiProgressBarElement (FUN_921F3090): its visual's ProgressBody plays the value's frame,
        // (value - min) * length / (max - min) (the timeline's length when min == max), as
        // XuiElementPlayTimeline(body, f, f, f, bLoop 1, bRecurse 1): held there, running. The element starts with
        // min 0, max 100, value 0 (its constructor 0x921F3068) and does this when its visual is set (message 9,
        // FUN_921F7D30), on SetValue (0x921F7CC8) and on its other messages.
        Element* body = visual_ ? visual_->Find("ProgressBody") : nullptr;
        if (!body)
            return;
        const int lo = int(GetInt("RangeMin", 0)), hi = int(GetInt("RangeMax", 100));
        const int value = int(GetInt("Value", 0));
        const int length = body->LastKeyFrame();
        const int frame = hi == lo ? length : int(int64_t(value - lo) * length / (hi - lo));
        body->PlayFrames(frame, frame, true, true);
    }

    bool Element::Playing() const
    {
        if (playing_)
            return true;
        for (const auto& c : children_)
            if (c->Playing())
                return true;
        return (visual_ && visual_->Playing()) || (imageScene_ && imageScene_->Playing());
    }

    bool Element::ConsoleRangeStep(float dtMs, bool& endReset)
    {
        // export_10384 (0x921EA9A8), the time of a timeline played over a looped range, in the console's float
        // milliseconds (frames x 16.666666, 0x920108B0; tolerance 0.1, 0x9213381C). Each step goes to the next named
        // frame inside the tick or by the tick's rest; a time within 0.1 of the range's end is clamped to it
        // (0x921EAB60); the end sends the time back to the range's start only when the unclamped time is at or past
        // the end (0x921EADA4, bLoop at +0x10). So a range played by the visual states (bLoop 1, XuiControlPlay-
        // VisualRangeEx 0x921E2420) rests on its start or on its end by float rounding: with a tick of exactly
        // 1/60 s, Normal 0..EndNormal 6 rests on EndNormal, 5..6 on Normal; the recompiled build's measured ticks
        // give either (rsys1 / rsys2). Returns false when the step met a goto (the mirror is left; our frames lead).
        const float kMs = std::bit_cast<float>(0x41855555u), kEps = std::bit_cast<float>(0x3DCCCCCDu);
        const auto& names = node_->namedFrames;
        const auto at = [&](int i) { return float(names[size_t(i)].frame) * kMs; };
        if (!consoleSynced_)
        {
            // XUITimeline_Play then the first run's zero step (0x921EA9F8): the time at the start, the named frames
            // there passed (FindNextNamedFrameAtTime 0x921E94F8 from time - 0.2).
            consoleSynced_ = true;
            consoleMs_ = float(int(frame_)) * kMs;
            consoleNext_ = -1;
            for (int i = 0; i < int(names.size()); i++)
                if ((consoleMs_ - std::bit_cast<float>(0x3E4CCCCDu)) + kEps <= at(i))
                {
                    consoleNext_ = i;
                    break;
                }
            while (consoleNext_ >= 0 && std::fma(float(names[size_t(consoleNext_)].frame), kMs, -kEps) <= consoleMs_)
            {
                if (names[size_t(consoleNext_)].command != Command::kPlay && names[size_t(consoleNext_)].command != Command::kStop)
                    return false;
                consoleNext_ = consoleNext_ + 1 < int(names.size()) ? consoleNext_ + 1 : -1;
            }
        }
        const float startMs = float(rangeStart_) * kMs, endMs = float(stopFrame_) * kMs;
        float rest = dtMs;
        endReset = false;
        for (int guard = 0; guard < 64; guard++)
        {
            float step = rest;
            if (consoleNext_ >= 0)
            {
                const float n = at(consoleNext_);
                if (n >= consoleMs_ && consoleMs_ + rest > n)
                {
                    step = n - consoleMs_;
                    if (step < kEps)
                        step = 0;
                }
            }
            const float unclamped = consoleMs_ + step;
            consoleMs_ = unclamped;
            if (unclamped >= endMs - kEps)
            {
                step = step - (unclamped - endMs);
                if (step < kEps)
                    step = 0;
                consoleMs_ = endMs;
            }
            const bool end = consoleMs_ >= std::fma(float(stopFrame_), kMs, -kEps); // +0x18, 0x921EAC28
            bool stop = false;
            if (consoleNext_ >= 0 && std::fma(float(names[size_t(consoleNext_)].frame), kMs, -kEps) <= consoleMs_)
            {
                const Command c = names[size_t(consoleNext_)].command;
                if (c != Command::kPlay && c != Command::kStop)
                    return false;
                stop = c == Command::kStop;
                consoleNext_ = consoleNext_ + 1 < int(names.size()) ? consoleNext_ + 1 : -1;
            }
            if (unclamped >= endMs)
            {
                consoleMs_ = startMs;
                endReset = true;
            }
            if (end || stop)
                break;
            if (step < kEps)
                step = kEps;
            rest -= step;
            if (!(rest > kEps))
                break;
        }
        return true;
    }

    void Element::Advance(float seconds)
    {
        const bool wasPlaying = playing_ && node_;
        const uint32_t endsBefore = timelineEnds_;
        // A looped range held on one frame (XuiElementPlayTimeline(e, f, f, f, bLoop 1): a progress bar's body) keeps
        // running: export_10384 runs every subtimeline each tick (XUISubtimeline_Run -> FUN_921EA188 evaluates the
        // keys at the time and sets the properties), so the frame's values are written again each frame, over what
        // the anchors set meanwhile (Guide.MP.Download's ProgressHighlight, Anchor 0xCF, scaled by its parent's shrink).
        if (playing_ && node_ && held_ && rangeLoop_)
            Sample();
        if (playing_ && node_ && !held_)
        {
            // The console's clock for a looped range (its tick in float milliseconds, FUN_92180AE0's conversion).
            bool consoleValid = false, consoleReset = true;
            if (rangeLoop_ && stopFrame_ >= 0 && rangeStart_ >= 0)
                consoleValid = ConsoleRangeStep(float(seconds * 1000.0f), consoleReset);
            float next = frame_ + seconds * 60.0f;
            // A looped range's end reached (export_10384, 0x921EA9A8): the time is clamped to the end, the end's
            // named frame applies (a stop command stops the timeline), then the time goes back to the range's start.
            bool reachedEnd = false;
            float overshoot = 0.0f;
            // Commands of the named frames passed (in order); the end of the requested range stops.
            for (int guard = 0; guard < 8 && playing_; guard++)
            {
                const NamedFrame* hit = nullptr;
                for (const NamedFrame& f : node_->namedFrames)
                    if (float(f.frame) > frame_ && float(f.frame) <= next && (!hit || f.frame < hit->frame))
                        if (f.command != Command::kPlay || (int(f.frame) == stopFrame_ && !rangeLoop_))
                            hit = &f;
                if (!hit)
                    break;
                if (hit->command == Command::kStop || (hit->command == Command::kPlay && int(hit->frame) == stopFrame_))
                {
                    reachedEnd = int(hit->frame) == stopFrame_;
                    next = float(hit->frame);
                    playing_ = false;
                    break;
                }
                const int target = FindNamedFrame(hit->target);
                if (target < 0)
                {
                    next = float(hit->frame);
                    playing_ = false;
                    break;
                }
                const float overshoot = next - float(hit->frame);
                frame_ = float(target);
                next = frame_ + overshoot;
                // A goto (commands 2-4, export_10384 0x921EACA4..0x921EACF0) plays the timeline again from the target
                // to its animation length (+0x34, the last key of its subtimelines; named frames do not count), not
                // looped: XUITimeline_Play(tl, target, target, length, 0, 0). An end at or before the target clamps
                // the time to that end at every step, and the timeline stays running there (17559's NoVisualVisual:
                // EndInitFocus "gotoandplay Loop", no keys: running at frame 0 for good).
                stopFrame_ = LastKeyFrame();
                rangeStart_ = target;
                rangeLoop_ = false;
                if (stopFrame_ <= target && hit->command != Command::kGotoAndStop)
                {
                    next = float(stopFrame_);
                    held_ = true;
                    break;
                }
                if (hit->command == Command::kGotoAndStop || hit->command == Command::kGoto)
                {
                    next = frame_;
                    playing_ = hit->command == Command::kGoto ? playing_ : false;
                    if (hit->command == Command::kGotoAndStop)
                        break;
                }
            }
            if (stopFrame_ >= 0 && playing_ && next >= float(stopFrame_) && frame_ <= float(stopFrame_))
            {
                overshoot = next - float(stopFrame_);
                next = float(stopFrame_);
                playing_ = rangeLoop_; // a looped range without a stop at its end plays on from its start
                reachedEnd = true;
            }
            // Stopped there, only the timeline's time goes back: its subtimelines (XUISubtimeline_Run, run before the
            // loop) keep the end's values. Playing on, the subtimelines loop over the same range.
            float resting = -1.0f;
            if (reachedEnd && rangeLoop_)
            {
                if (playing_)
                    next = float(rangeStart_) + overshoot; // TODO: export_10384 holds an unreset end one tick
                else if (!consoleValid || consoleReset)
                    resting = float(rangeStart_);
                // else: the console's time stayed on the end (clamped there short of it): it rests on the end.
            }
            if (loop_ && playing_)
            {
                const float length = float(LastKeyFrame() + 1);
                if (length > 1 && next >= length)
                    next = std::fmod(next, length);
            }
            frame_ = next;
            Sample();
            if (resting >= 0.0f)
                frame_ = resting;
            if (reachedEnd)
                timelineEnds_++;
        }
        // Stopped otherwise (a stop command, a goto without its target): an end too.
        if (wasPlaying && !playing_ && timelineEnds_ == endsBefore)
            timelineEnds_++;
        for (auto& c : children_)
            c->Advance(seconds);
        if (visual_)
            visual_->Advance(seconds);
        if (imageScene_)
            imageScene_->Advance(seconds);
    }

    void Element::Sample(bool sounds)
    {
        if (!node_)
            return;
        std::vector<Element*> dirty; // sounds whose File changed to a path
        for (const Timeline& t : node_->timelines)
        {
            if (t.keys.empty())
                continue;
            Element* target = nullptr;
            for (auto& c : children_)
                if (c->id_ == t.target)
                {
                    target = c.get();
                    break;
                }
            if (!target)
                continue;
            size_t k = 0;
            while (k + 1 < t.keys.size() && float(t.keys[k + 1].frame) <= frame_)
                k++;
            const KeyFrame& a = t.keys[k];
            const bool between = k + 1 < t.keys.size() && float(a.frame) <= frame_;
            for (size_t i = 0; i < t.tracks.size(); i++)
            {
                const Track& track = t.tracks[i];
                if (!track.def || i >= a.values.size())
                    continue;
                if (track.name == "File")
                {
                    // A string holds its key's value (no interpolation). The sound plays after the key's other
                    // tracks (its Volume) are applied, as XUI's timer plays it later.
                    if (SetSoundFile(*target, a.values[i]) && sounds)
                        dirty.push_back(target);
                    continue;
                }
                if (track.name == "State" &&
                    (target->className_ == "XuiSoundXAudio" || target->className_ == "XuiSoundXACT"))
                {
                    // XuiSoundElement::_SetState (dash 0x922048E0): a State that differs from the current one is
                    // stored (+4) and the sound marked dirty (SetDirty 0x922046F0), as a File / Cue change does.
                    const Value* current = target->Get("State");
                    const int64_t was = current ? current->i : 2;
                    if (a.values[i].i != was)
                    {
                        target->Set("State", a.values[i]);
                        if (sounds)
                            dirty.push_back(target);
                    }
                    continue;
                }
                if (track.name == "Cue" && target->className_ == "XuiSoundXACT")
                {
                    // XuiSoundXACTElement::_SetCue (dash 0x921DCE40): as File above, played by the sound's timer.
                    if (SetSoundCue(*target, a.values[i]) && sounds)
                        dirty.push_back(target);
                    continue;
                }
                Value v = a.values[i];
                if (between && a.interpolation != Interpolation::kNone)
                {
                    const KeyFrame& b = t.keys[k + 1];
                    float f = std::clamp((frame_ - float(a.frame)) / float(b.frame - a.frame), 0.0f, 1.0f);
                    v = Interpolate(a.values[i], b.values[i], CurveFraction(a, f));
                }
                ApplyTrack(*target, track, v);
            }
        }
        // The sound's timer (XuiSoundElement 0x92204B48, message 0x27 for its timer 0xAABBCCDD): a dirty sound plays
        // when its State has bit 2 (Play; State's default, FUN_921D0CB0) and a sound to play is set; State bit 4
        // (Stop) stops it. Ours: a stop lets the voice end by itself (the player keeps no handle per element);
        // State 8's wait (GetState bit 1) is not modelled.
        for (size_t n = 0; n < dirty.size(); n++)
        {
            Element* e = dirty[n];
            if (std::find(dirty.begin(), dirty.begin() + std::ptrdiff_t(n), e) != dirty.begin() + std::ptrdiff_t(n))
                continue; // once, in the order its tracks marked it
            const Value* state = e->Get("State");
            if (state && (state->i & 2) == 0)
                continue;
            if ((e->className_ == "XuiSoundXACT" ? e->GetString("Cue") : e->GetString("File")).empty())
                continue;
            e->StartSound();
        }
    }

    void host::SetSoundPlayer(SoundPlayer player)
    {
        g_soundPlayer = player;
    }

    void host::SetCuePlayer(CuePlayer player)
    {
        g_cuePlayer = player;
    }

    namespace
    {
        std::atomic<host::VisualHook> g_visualDiscarding = nullptr, g_visualRemade = nullptr;
    }

    void host::SetVisualHooks(VisualHook discarding, VisualHook remade)
    {
        g_visualDiscarding = discarding;
        g_visualRemade = remade;
    }

    // XuiSoundXACTElement::_SetCue (dash 0x921DCE40): a Cue string that differs from the current one (FUN_921CB1E8) is
    // stored (export_10059) and the sound marked dirty (XuiSoundSetDirty). An empty Cue plays nothing.
    bool Element::SetSoundCue(Element& target, const Value& value)
    {
        if (value.type != Type::kString)
            return false;
        const Value* current = target.Get("Cue");
        if (current && current->type == Type::kString && current->s == value.s)
            return false;
        target.Set("Cue", value);
        return !value.s.empty();
    }

    // XuiSoundXAudioElement::_SetFile (dash 0x921DBB40): a File different from the current one is stored; a non-empty
    // one marks the sound dirty, and its timer plays it (XuiSoundElement 0x92204B48, State's default 2 = play).
    bool Element::SetSoundFile(Element& target, const Value& value)
    {
        if (value.type != Type::kString)
            return false;
        const Value* current = target.Get("File");
        if (current && current->type == Type::kString && current->s == value.s)
            return false;
        target.Set("File", value);
        return !value.s.empty();
    }

    void Element::StartSound()
    {
        if (className_ == "XuiSoundXACT")
        {
            const host::CuePlayer cues = g_cuePlayer.load();
            if (!cues)
                return;
            const std::string bank = GetString("SoundBank"), waves = GetString("WaveBank"), cue = GetString("Cue");
            cues({ bank, waves, basePackage_, cue, this });
            return;
        }
        const host::SoundPlayer player = g_soundPlayer.load();
        if (!player || !assets_)
            return;
        const std::string file = GetString("File");
        const Package::Entry* e = assets_->FindEntry(file, basePackage_);
        if (!e)
        {
            static std::mutex mutex;
            static std::set<std::string> reported;
            std::lock_guard lock(mutex);
            if (reported.insert(basePackage_ + "|" + file).second)
                Log("System UI: sound {} (base {}) not found", file, basePackage_);
            return;
        }
        player({ e->data, e->size, file, GetFloat("Volume", 0.0f), this });
    }

    bool Element::FindOwnVisual(const Node*& v, const Scene*& skin, std::string& skinBase) const
    {
        if (!assets_)
            return false;
        const std::string visualName = GetString("Visual");
        // XUI's visual lookup (the 17559 dash's FUN_921F0508 path; xam 0x817C2490) asks the element's visual prefix
        // (XM_GET_VISUAL_PREFIX 0x22, answered by the nearest element that has one) and tries prefix + name first.
        std::string prefix;
        for (const Element* p = this; p && prefix.empty(); p = p->parent_)
            prefix = p->GetString("VisualPrefix");
        // The prefixed visuals are those of the asset set the visual was last made from (an app's: XUI's visual table
        // is one for every skin loaded).
        Assets& prefixed = visualLookup_ ? *visualLookup_ : *assets_;
        if (!prefix.empty() && !visualName.empty() && !visualName.starts_with(prefix) &&
            prefixed.FindVisual(prefix + visualName, v, skin, skinBase, scene_, basePackage_))
            return true;
        if (!visualName.empty())
            return assets_->FindVisual(visualName, v, skin, skinBase, scene_, basePackage_);
        // No Visual: the skin's visual named after the class, else after its nearest base class that has one
        // (an XuiNavButton draws as XuiButton: the Blades skins have no XuiNavButton visual, 1888's Console
        // Settings buttons have no Visual).
        const std::vector<const ClassDef*> chain = ClassChain(className_);
        bool found = assets_->FindVisual(className_, v, skin, skinBase, scene_, basePackage_);
        for (auto it = chain.rbegin(); !found && it != chain.rend(); ++it)
            found = assets_->FindVisual((*it)->name, v, skin, skinBase, scene_, basePackage_);
        return found;
    }

    void Element::DiscardResources(uint32_t flags)
    {
        // XuiElementDiscardResources (0x921E3250): XuiMessageDiscardResources (0x28, the flags) to the whole tree
        // (export_10035). XuiControl (FUN_921FB618) with flag 0x10: export_10238 -> FUN_921ECC48 destroys its visual
        // (export_10029) and clears flag 4, so its next XM_RENDER / XM 0x29 makes the visual again (FUN_921F0508) and
        // plays its state. TODO: the other classes' 0x28 (images' textures, text) and flags 1 / 4 (export_10438,
        // FUN_922274A8: caches) are not modelled; nothing of ours holds those per tree.
        if ((flags & 0x10) && visual_ && IsControlClass(className_))
        {
            if (const host::VisualHook hook = g_visualDiscarding.load())
                hook(this, visual_.get());
            visual_.reset();
            visualStarted_ = false;
            visualDiscarded_ = true;
        }
        for (auto& c : children_)
            c->DiscardResources(flags);
    }

    void Element::RemakeVisual()
    {
        // The next XM_RENDER of a control whose visual was discarded (flag 4 clear): message 9 makes it again
        // (FUN_921FB618 -> export_10239 -> FUN_921F0508), as at the control's creation (Build), then its state plays.
        visualDiscarded_ = false;
        const Node* v = nullptr;
        const Scene* skin = nullptr;
        std::string skinBase;
        if (!FindOwnVisual(v, skin, skinBase))
            return;
        visual_.reset(new Element());
        visual_->owner_ = this;
        visual_->Build(*assets_, *skin, *v, skinBase, nullptr);
        visual_->SetSize(Width(), Height());
        visual_->AutoplayTree();
        visualStarted_ = false;
        // The visual is added as the control's child (FUN_921F0508 -> export_10092 AddChild, FUN_921FA3E8): a child
        // whose layout is dirty (+0xB4 0x800000) marks the control and every ancestor dirty (FUN_921EC6D8), so a
        // layout panel above it measures the control again on the next layout pass, now with its visual (a hub
        // slot's XuiHtmlControl, discarded by DiscardXuiResources before its first layout: its "22-" grid row was
        // sized while it had no presenter). INFER: a freshly made visual is dirty (not read where elements are
        // created).
        InvalidateLayout();
        if (IsProgressBarClass(className_))
            ApplyProgress();
        if (IsSliderClass(className_))
            ApplySlider();
        if (const host::VisualHook hook = g_visualRemade.load())
            hook(this, visual_.get());
    }

    void Element::RebuildVisual(Assets* lookup)
    {
        // An element made without assets (by code) takes the lookup's.
        if (!assets_)
            assets_ = lookup;
        if (!assets_)
            return;
        const Node* v = nullptr;
        const Scene* skin = nullptr;
        std::string skinBase;
        const std::string name = GetString("Visual");
        if (lookup)
            visualLookup_ = lookup;
        Assets& from = lookup ? *lookup : *assets_;
        if (name.empty() || !from.FindVisual(name, v, skin, skinBase, scene_, basePackage_))
        {
            visual_.reset();
            return;
        }
        // A visual of states plays the control's resting state; one without (a pure animation) starts looping.
        visual_.reset(new Element());
        visual_->owner_ = this;
        visual_->Build(*assets_, *skin, *v, skinBase, nullptr);
        visual_->SetSize(Width(), Height());
        // The visual is made with autoplay (FUN_921F0508 -> FUN_921E79F0 -> FUN_921E73F8 -> FUN_921E6828): every
        // element made from the skin starts its own timeline, XUITimeline_Play(t, 0, 0, -1, 1, 1), until a stop.
        // The control's state play below then replaces the visual's own (and its children's where the visual does
        // not disable recursion). HubSlotContainer (DisableTimelineRecursion) keeps _slotGroup on EndNormal so.
        // TODO: a control made without autoplay (+0xB4 & 0x2000, FUN_921E00D0) makes its visual without it.
        visual_->AutoplayTree();
        InvalidateLayout(); // AddChild of a dirty child (see RemakeVisual)
        if (visual_->node_ && visual_->node_->namedFrames.empty())
            visual_->PlayLooping();
        else
            PlayVisualState(focused ? "Focus" : enabled ? "Normal" : "NormalDisable");
        if (IsProgressBarClass(className_))
            ApplyProgress();
        if (IsSliderClass(className_))
            ApplySlider();
    }

    void Element::ApplyTrack(Element& target, const Track& track, const Value& value)
    {
        const size_t dot = track.name.find('.');
        if (dot == std::string::npos)
        {
            if (track.name == "Width" || track.name == "Height")
            {
                // Resizing re-anchors the children, as XuiElementSetBounds does.
                const float w = track.name == "Width" ? value.f : target.Width();
                const float h = track.name == "Height" ? value.f : target.Height();
                target.SetSize(w, h);
                return;
            }
            // A Visual key swaps the control's visual (the Blades RootScene's colour layers and tab jewels change
            // from blade_1_bgcolor to blade_2_bgcolor ... as the blades turn).
            if (track.name == "Visual" && value.type == Type::kString && IsControlClass(target.className_) &&
                value.s != target.GetString("Visual"))
            {
                target.Set(track.name, value);
                target.RebuildVisual();
                return;
            }
            // The setters of Position and Scale (anchor reference, anchor-scaled axes), Anchor (FUN_921CA7A8 records
            // the reference) and CenterPivot (FUN_921F6820 centres the pivot).
            if ((track.name == "Position" || track.name == "Scale") && value.type == Type::kVector)
            {
                target.SetVector(track.name, value.v);
                return;
            }
            target.Set(track.name, value);
            if (track.name == "Anchor")
                target.RecordAnchorRef();
            else if (track.name == "CenterPivot" && value.type == Type::kBool && value.b)
                target.SetVector("Pivot", { target.Width() * 0.5f, target.Height() * 0.5f, 0.0f });
            return;
        }
        // A value inside a property object (Fill.FillColor, Fill.Gradient.StopPos[1]).
        target.SetObjectValue(track.name, value, track.hasIndex, track.element);
    }

    namespace
    {
        std::vector<std::string_view> DottedPath(std::string_view name)
        {
            std::vector<std::string_view> path;
            while (!name.empty())
            {
                const size_t p = name.find('.');
                path.push_back(name.substr(0, p));
                name = p == std::string_view::npos ? std::string_view() : name.substr(p + 1);
            }
            return path;
        }
    }

    bool Element::SetObjectValue(std::string_view dotted, const Value& value)
    {
        return SetObjectValue(dotted, value, false, 0);
    }

    bool Element::SetObjectValue(std::string_view dotted, const Value& value, bool indexed, uint32_t element)
    {
        const std::vector<std::string_view> path = DottedPath(dotted);
        if (path.size() < 2)
            return false;
        const PropTable* table = ObjectTable(className_, path[0]);
        if (!table)
            return false;
        Value object = Get(path[0]) ? *Get(path[0]) : Value{ Type::kObject };
        object.type = Type::kObject;
        object.object = WithValue(object.object, *table, path, 1, indexed, element, value);
        Set(path[0], object);
        return true;
    }

    const Value* Element::GetObjectValue(std::string_view dotted) const
    {
        const std::vector<std::string_view> path = DottedPath(dotted);
        if (path.size() < 2)
            return nullptr;
        const Value* v = Get(path[0]);
        for (size_t i = 1; v && i < path.size(); i++)
            v = v->object ? v->object->Find(path[i]) : nullptr;
        return v;
    }

    // ---- Rendering ----

    Affine Element::LocalTransform() const
    {
        const Vec3 position = GetVector("Position", {});
        const Vec3 scale = GetVector("Scale", { 1, 1, 1 });
        // CenterPivot is kept in Pivot by the size and CenterPivot setters (FUN_921CBED8), as the console stores it.
        const Vec3 pivot = GetVector("Pivot", {});
        const Value* r = Get("Rotation");
        Affine rotation;
        if (r && r->type == Type::kQuaternion)
        {
            // Rotation matrix of the quaternion, the 2D part (row-vector convention like D3DX).
            const Quat q = r->q;
            rotation.a = 1 - 2 * (q.y * q.y + q.z * q.z);
            rotation.b = 2 * (q.x * q.y + q.z * q.w);
            rotation.c = 2 * (q.x * q.y - q.z * q.w);
            rotation.d = 1 - 2 * (q.x * q.x + q.z * q.z);
        }
        return Affine::Translate(-pivot.x, -pivot.y)
            .Then(Affine::Scale(scale.x, scale.y))
            .Then(rotation)
            .Then(Affine::Translate(pivot.x, pivot.y))
            .Then(Affine::Translate(position.x, position.y));
    }

    void Element::Render(Assets& assets, Surface& canvas, const Affine& toDevice, float opacity, const ClipRect& clip,
                         uint32_t colorFactor)
    {
        const RenderCaptureScope capture(this); // tree_dump.h: what a frame draws from the top
        if (!Shown() || debugHidden)
            return;
        const Affine world = LocalTransform().Then(toDevice);
        const float op = opacity * GetFloat("Opacity", 1.0f);
        if (op <= 0.0f)
            return;
        if ((visual_ && !visualStarted_) || (!visual_ && visualDiscarded_))
            StartVisual(); // its first XM_RENDER (FUN_921FB618, message 0), or the first after a discard
        if (layoutDirty_)
            UpdateLayout(assets); // XUI's layout pass before drawing (FUN_921EF6A0)
        ClipRect inner = clip;
        if (GetBool("ClipChildren", false))
        {
            const Vec2 p0 = world.Apply({ 0, 0 }), p1 = world.Apply({ Width(), Height() });
            inner.x0 = std::max(clip.x0, int(std::ceil(std::min(p0.x, p1.x) - 0.5f)));
            inner.y0 = std::max(clip.y0, int(std::ceil(std::min(p0.y, p1.y) - 0.5f)));
            inner.x1 = std::min(clip.x1, int(std::ceil(std::max(p0.x, p1.x) - 0.5f)));
            inner.y1 = std::min(clip.y1, int(std::ceil(std::max(p0.y, p1.y) - 0.5f)));
        }
        renderFactor_ = MulColor(colorFactor, GetColor("ColorFactor", 0xFFFFFFFF));
        // BlendMode (XUI_BLEND_MODE): this element's and, unless they set their own, its children's draws.
        const int64_t blend = GetInt("BlendMode", 0);
        std::optional<ScopedBlend> scopedBlend;
        if (blend >= 1 && blend <= 6)
            scopedBlend.emplace(BlendMode(blend));
        // ColorWriteFlags (XUI's D3DCOLORWRITEENABLE: 1 red, 2 green, 4 blue, 8 alpha): an element that writes no
        // colour only shapes the target's alpha (the NXE dashboards' tile corner masks, CornerMask.png with 8, over
        // tiles drawn with 7). The overlay composites colour as it is drawn, so such an element is not drawn (its
        // rounded corners are lost); its children still are.
        if (GetInt("ColorWriteFlags", 0xF) & 7)
        {
            parentToDevice_ = toDevice;
            SetProbeLabel(&id_);
            RenderSelf(assets, canvas, world, op, inner);
        }
        if (visual_)
            visual_->Render(assets, canvas, world, op, inner, renderFactor_);
        for (auto& c : children_)
            c->Render(assets, canvas, world, op, inner, renderFactor_);
    }

    void Element::RenderSelf(Assets& assets, Surface& canvas, const Affine& world, float opacity, const ClipRect& clip)
    {
        if (className_ == "XuiFigure")
            RenderFigure(assets, canvas, world, opacity, clip);
        else if (className_ == "XuiImage")
        {
            // A picture set by code (XuiImageElementSetImage with a texture: a gamer picture) replaces ImagePath.
            const std::string path = GetString("ImagePath");
            if (!image && path.size() > 4 && EndsWithXur(path))
            {
                MakeImageScene(assets);
                if (imageScene_ && imageScene_->Width() > 0 && imageScene_->Height() > 0)
                {
                    const Affine fit = Affine::Scale(Width() / imageScene_->Width(), Height() / imageScene_->Height());
                    imageScene_->Render(assets, canvas, fit.Then(world), opacity, clip);
                }
            }
            else if (image)
                RenderImage(assets, canvas, world, opacity, clip, image, uint32_t(GetInt("SizeMode", 0)));
            else if (!path.empty())
                RenderImage(assets, canvas, world, opacity, clip, assets.LoadImage(path, basePackage_),
                            uint32_t(GetInt("SizeMode", 0)));
        }
        else if (className_ == "XuiImagePresenter")
        {
            Element* control = Control();
            const Image* image = nullptr;
            const int64_t association = GetInt("DataAssociation", 0);
            if (control && association >= 0 && association < kDataSlots && control->dataVisual[association])
            {
                Element* v = control->dataVisual[association].get();
                if (v->Width() != Width() || v->Height() != Height())
                    v->SetSize(Width(), Height());
                v->Render(assets, canvas, world, opacity, clip, renderFactor_);
                return;
            }
            if (control && association > 0 && association < kDataSlots)
                image = control->dataImage[association];
            else if (control)
                image = control->image ? control->image :
                    control->imagePath.empty() ? nullptr : assets.LoadImage(control->imagePath, control->imageBase);
            if (!image)
                image = this->image; // a scene's own presenter given a picture by code (828's achievementImage)
            if (image)
                RenderImage(assets, canvas, world, opacity, clip, image, uint32_t(GetInt("SizeMode", 0)));
        }
        else if (className_ == "XuiAvatar")
        {
            // The avatar a runtime rendered for this element (17559 dash: CXuiAvatar's XM_RENDER, FUN_9276FAC0,
            // XuiFillRect(0, 0, W, H) with its render texture), set by code as `image`, stretched over the element.
            if (image)
                RenderImage(assets, canvas, world, opacity, clip, image, 4);
        }
        else if (className_ == "XuiCompVideo")
        {
            // A video player's frame (the 17559 dash's MBR player, luambrvideo.cpp SetVideoControl: the player draws
            // into the control), set by code as `image`. INFER: stretched over the element, as the avatar's.
            if (image)
                RenderImage(assets, canvas, world, opacity, clip, image, 4);
        }
        else if (className_ == "XuiNineGrid")
            RenderNineGrid(assets, canvas, world, opacity, clip);
        else if (className_ == "XuiHtmlElement" || className_ == "XuiHtmlPresenter")
            RenderHtml(assets, canvas, world, opacity, clip); // html.cpp (a presenter shows its XuiHtmlControl's text)
        else if (className_ == "XuiText")
            RenderText(assets, canvas, world, opacity, clip, Utf16(GetString("Text")));
        else if (className_ == "XuiTextPresenter")
        {
            // Text a program gave this presenter itself (C4LineBtn fills each of btn_4Line's eight presenters by id)
            // comes first; else the control's data.
            if (!text.empty())
                RenderText(assets, canvas, world, opacity, clip, text);
            else if (Element* control = Control())
            {
                const int64_t association = GetInt("DataAssociation", 0);
                RenderText(assets, canvas, world, opacity, clip,
                           association > 0 && association < kDataSlots ? control->dataText[association] : control->text);
            }
        }
    }

    void Element::RenderFigure(Assets& assets, Surface& canvas, const Affine& world, float opacity,
                               const ClipRect& clip)
    {
        const Value* points = Get("Points");
        const Value* fill = Get("Fill");
        if (!points || !fill || !fill->object)
            return;
        const FigurePath* path = scene_->Figure(points->custom);
        if (!path || path->points.size() < 2)
            return;
        const float w = Width(), h = Height();
        const float sx = path->width > 0 ? w / path->width : 1.0f, sy = path->height > 0 ? h / path->height : 1.0f;
        // XUI draws in 3D with a perspective divide: the matrix it hands the GPU per element (traced from the
        // recompiled 1888's draws, MC_GPU_TRACE) ends in w = 0.001 z + 1, the device position divided by it about
        // the target's origin (its top-left), what lies at w <= 0 clipped. Only an element tilted out of the screen
        // (a rotation with x / y parts) has a z that matters: it goes through its full 3D transform here.
        constexpr float perspective = 0.001f;
        const Value* rotationValue = Get("Rotation");
        const bool tilted = perspective != 0.0f && rotationValue && rotationValue->type == Type::kQuaternion &&
            (std::abs(rotationValue->q.x) > 1e-4f || std::abs(rotationValue->q.y) > 1e-4f);
        // An element point -> homogeneous device coordinates (x w, y w, w): device = (x w / w, y w / w). Linear in the
        // point, so the element -> device map is a homography.
        struct H3 { double x, y, w; };
        auto homogeneous = [&](Vec2 p) -> H3 {
            if (!tilted)
            {
                const Vec2 d = world.Apply(p);
                return { d.x, d.y, 1.0 };
            }
            const Quat q = rotationValue->q;
            const float r[3][3] = {
                { 1 - 2 * (q.y * q.y + q.z * q.z), 2 * (q.x * q.y + q.z * q.w), 2 * (q.x * q.z - q.y * q.w) },
                { 2 * (q.x * q.y - q.z * q.w), 1 - 2 * (q.x * q.x + q.z * q.z), 2 * (q.y * q.z + q.x * q.w) },
                { 2 * (q.x * q.z + q.y * q.w), 2 * (q.y * q.z - q.x * q.w), 1 - 2 * (q.x * q.x + q.y * q.y) } };
            const Vec3 pivot = GetVector("Pivot", {}), scale = GetVector("Scale", { 1, 1, 1 }),
                       position = GetVector("Position", {});
            const float v[3] = { (p.x - pivot.x) * scale.x, (p.y - pivot.y) * scale.y, (0 - pivot.z) * scale.z };
            const float X = v[0] * r[0][0] + v[1] * r[1][0] + v[2] * r[2][0] + pivot.x + position.x;
            const float Y = v[0] * r[0][1] + v[1] * r[1][1] + v[2] * r[2][1] + pivot.y + position.y;
            const float Z = v[0] * r[0][2] + v[1] * r[1][2] + v[2] * r[2][2] + pivot.z + position.z;
            const Vec2 d = parentToDevice_.Apply({ X, Y });
            return { d.x, d.y, 1.0 + double(perspective) * Z };
        };
        std::vector<H3> hull;
        auto project = [&](Vec2 p) -> Vec2 {
            hull.push_back(homogeneous(p));
            return world.Apply(p);
        };
        // Flatten the cubic segments (point, its two controls, the next point) in element space, then to the device.
        std::vector<Vec2> polygon;
        const size_t n = path->points.size();
        const bool closed = GetBool("Closed", true);
        for (size_t i = 0; i < (closed ? n : n - 1); i++)
        {
            const FigurePoint& p = path->points[i];
            const FigurePoint& q = path->points[(i + 1) % n];
            const Vec2 p0{ p.x * sx, p.y * sy }, c1{ p.c1x * sx, p.c1y * sy }, c2{ p.c2x * sx, p.c2y * sy },
                p3{ q.x * sx, q.y * sy };
            const float len = std::hypot(c1.x - p0.x, c1.y - p0.y) + std::hypot(c2.x - c1.x, c2.y - c1.y) +
                std::hypot(p3.x - c2.x, p3.y - c2.y);
            const bool straight = (c1.x == p0.x && c1.y == p0.y && c2.x == p3.x && c2.y == p3.y) ||
                std::abs((p3.x - p0.x) * (c1.y - p0.y) - (p3.y - p0.y) * (c1.x - p0.x)) < 1e-3f &&
                std::abs((p3.x - p0.x) * (c2.y - p0.y) - (p3.y - p0.y) * (c2.x - p0.x)) < 1e-3f;
            const int steps = straight ? 1 : std::clamp(int(len * 2), 4, 64);
            for (int s = 0; s < steps; s++)
            {
                const float t = float(s) / float(steps), u = 1 - t;
                polygon.push_back(project({ u * u * u * p0.x + 3 * u * u * t * c1.x + 3 * u * t * t * c2.x +
                                                t * t * t * p3.x,
                                            u * u * u * p0.y + 3 * u * u * t * c1.y + 3 * u * t * t * c2.y +
                                                t * t * t * p3.y }));
            }
        }
        if (!closed)
        {
            const FigurePoint& last = path->points[n - 1];
            polygon.push_back(project({ last.x * sx, last.y * sy }));
        }

        if (tilted)
        {
            // The near plane: what lies at w <= 0.01 is behind the projection and clipped away (Sutherland-Hodgman),
            // as the GPU clips before it divides.
            constexpr double kNear = 0.01;
            std::vector<H3> clipped;
            for (size_t i = 0; i < hull.size(); i++)
            {
                const H3& a = hull[i];
                const H3& b = hull[(i + 1) % hull.size()];
                const bool ain = a.w >= kNear, bin = b.w >= kNear;
                if (ain)
                    clipped.push_back(a);
                if (ain != bin)
                {
                    const double t = (kNear - a.w) / (b.w - a.w);
                    clipped.push_back({ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, kNear });
                }
            }
            polygon.clear();
            for (const H3& c : clipped)
                polygon.push_back({ float(c.x / c.w), float(c.y / c.w) });
            if (polygon.size() < 3)
                return;
        }

        const Node& brush = *fill->object;
        auto prop = [&](std::string_view name) { return brush.Find(name); };
        const Value* fillType = prop("FillType");
        const int type = fillType ? int(fillType->i) : 1;
        if (type == 0)
            return;
        const uint32_t factor = renderFactor_;
        const Value* fillColorValue = prop("FillColor");
        const uint32_t fillColor = fillColorValue ? fillColorValue->color : 0xFF000000;
        Paint paint;
        if (type == 1)
        {
            paint.color = ArgbToRgba(MulColor(fillColor, factor));
            paint.color.a *= opacity;
            canvas.FillPaint(polygon, paint, clip);
            return;
        }
        // Brush space (FillProperty::GetFillXForm). Transform version 1 (UpdateXFormV1): uv = ((p - centre +
        // T * size) R) S/g + 0.5, g = min(w, h) for linear gradients, max(w, h) for radial ones, the texture size for
        // textures. Version 0 scales before it rotates and translates in brush units: gradients
        // (UpdateXFormLinearV0) uv = ((p / size - 0.5) S R + 0.5) + T, textures (UpdateXFormV0) uv = ((p - centre) S R +
        // centre) / texture size + T. (Row vectors; R = XuiMatrixRotationZ(Rotation degrees).)
        const Value* tr = prop("Translation");
        const Value* sc = prop("Scale");
        const Value* rot = prop("Rotation");
        const Vec3 T = tr ? tr->v : Vec3{};
        const Vec3 S = sc ? sc->v : Vec3{ 1, 1, 1 };
        const float theta = (rot ? rot->f : 0.0f) * std::numbers::pi_v<float> / 180.0f;
        const Value* version = prop("TransformVersion");
        const bool version1 = version && version->i == 1;
        const Image* texture = nullptr;
        float gw, gh;
        if (type == 4)
        {
            const Value* file = prop("TextureFileName");
            texture = file ? assets.LoadImage(file->s, basePackage_) : nullptr;
            if (!texture)
                return;
            gw = float(texture->width);
            gh = float(texture->height);
        }
        else
            gw = gh = type == 2 ? std::min(w, h) : std::max(w, h);
        const float cosT = std::cos(theta), sinT = std::sin(theta);
        const Affine rotate{ cosT, sinT, -sinT, cosT, 0, 0 };
        // Element space -> brush space (u, v).
        Affine brushSpace;
        if (version1)
            brushSpace = Affine::Translate(-w / 2 + T.x * w, -h / 2 + T.y * h)
                .Then(rotate)
                .Then(Affine::Scale(S.x / gw, S.y / gh))
                .Then(Affine::Translate(0.5f, 0.5f));
        else
        {
            // Gradients work in units of the figure's size, textures in element units.
            const float bw = type == 4 ? 1.0f : w, bh = type == 4 ? 1.0f : h;
            brushSpace = Affine::Translate(-w / 2, -h / 2).Then(Affine::Scale(S.x / bw, S.y / bh)).Then(rotate);
            brushSpace = type == 4
                ? brushSpace.Then(Affine::Translate(w / 2, h / 2))
                      .Then(Affine::Scale(1 / gw, 1 / gh))
                      .Then(Affine::Translate(T.x, T.y))
                : brushSpace.Then(Affine::Translate(0.5f + T.x, 0.5f + T.y));
        }
        const Affine toBrush = world.Inverse().Then(brushSpace);
        if (type == 4)
        {
            paint.kind = Paint::Kind::kTexture;
            paint.image = texture;
            paint.toTexel = toBrush.Then(Affine::Scale(gw, gh));
            paint.wrapU = paint.wrapV = Wrap::kWrap;
            paint.tint = ArgbToRgba(factor);
            paint.tint.a *= opacity;
            canvas.FillPaint(polygon, paint, clip);
            return;
        }
        paint.kind = type == 2 ? Paint::Kind::kLinear : Paint::Kind::kRadial;
        paint.toBrush = toBrush;
        if (const char* traceId = std::getenv("XUI_TRACE_ID"); traceId && id_ == traceId)
            Log("trace {}: opacity {:.4f} S ({:.4f} {:.4f}) T ({:.4f} {:.4f}) rotation {:.1f}", id_, opacity, S.x, S.y, T.x,
                T.y, theta * 180.0f / std::numbers::pi_v<float>);
        if (tilted)
        {
            // Device -> element: the inverse of the element -> device homography (its columns from the linear map's
            // values at (0, 0), (1, 0), (0, 1)), then element -> brush.
            const H3 o = homogeneous({ 0, 0 }), ux = homogeneous({ 1, 0 }), vy = homogeneous({ 0, 1 });
            const double m[9] = { ux.x - o.x, vy.x - o.x, o.x, ux.y - o.y, vy.y - o.y, o.y, ux.w - o.w, vy.w - o.w, o.w };
            const double inv[9] = { m[4] * m[8] - m[5] * m[7], m[2] * m[7] - m[1] * m[8], m[1] * m[5] - m[2] * m[4],
                                    m[5] * m[6] - m[3] * m[8], m[0] * m[8] - m[2] * m[6], m[2] * m[3] - m[0] * m[5],
                                    m[3] * m[7] - m[4] * m[6], m[1] * m[6] - m[0] * m[7], m[0] * m[4] - m[1] * m[3] };
            // device -> element -> brush (the affine brushSpace)
            const Affine& b = brushSpace;
            const double ex[3] = { inv[0], inv[1], inv[2] }, ey[3] = { inv[3], inv[4], inv[5] };
            const double ew[3] = { inv[6], inv[7], inv[8] };
            for (int i = 0; i < 3; i++)
            {
                paint.projection[i] = float(b.a * ex[i] + b.c * ey[i] + b.tx * ew[i]);
                paint.projection[3 + i] = float(b.b * ex[i] + b.d * ey[i] + b.ty * ew[i]);
                paint.projection[6 + i] = float(ew[i]);
            }
            paint.projective = true;
        }
        paint.factor = factor;
        paint.opacity = opacity;
        if (const Value* gradient = prop("Gradient"); gradient && gradient->object)
        {
            const Node& g = *gradient->object;
            const Value* count = g.Find("NumStops");
            std::vector<Value> colors, positions;
            for (const Property& p : g.props)
            {
                if (std::string_view(p.def->name) == "StopColor")
                    colors = p.values;
                if (std::string_view(p.def->name) == "StopPos")
                    positions = p.values;
            }
            const size_t n2 = std::min({ size_t(count ? count->i : 0), colors.size(), positions.size() });
            for (size_t i = 0; i < n2; i++)
                paint.stops.push_back({ positions[i].f, colors[i].color });
        }
        if (paint.stops.empty())
            paint.stops.push_back({ 0.0f, fillColor });
        paint.table = GradientTable(paint.stops);
        canvas.FillPaint(polygon, paint, clip);
    }

    void Element::RenderImage(Assets&, Surface& canvas, const Affine& world, float opacity, const ClipRect& clip,
                              const Image* image, uint32_t sizeMode)
    {
        if (!image || image->width == 0)
            return;
        float w = Width(), h = Height();
        const float iw = float(image->width), ih = float(image->height);        // Image placement in the element (XUI_IMAGE_PRESENTER_MODE / XuiImage SizeMode).
        float x = 0, y = 0, dw = iw, dh = ih;
        // FUN_921F36A0 (XuiImage's placement, from its XM_RENDER FUN_921F8A98 via FUN_921F3C30): an element of width
        // or height 0 leaves the image's rectangle (+0x20) as it was and draws it with no further transform: the
        // placement its last render with a size gave. Ours: that placement, else the one its authored size gives (the
        // console renders the element before its grid sizes it: the search results' _imgBing, SizeMode 16, 62 x 23 in
        // a grid column its 0 x 0 measure gives 0).
        const bool zero = w == 0 || h == 0;
        if (zero && placed_)
        {
            x = placedX_, y = placedY_, dw = placedW_, dh = placedH_;
            goto placedDone;
        }
        if (zero)
        {
            w = authoredW_;
            h = authoredH_;
            if (w == 0 || h == 0)
                return;
        }
        if (sizeMode & 4)
        {
            dw = w;
            dh = h;
        }
        else if (!(sizeMode & (8 | 16)) && (sizeMode & (0x20 | 0x40)))
        {
            // FUN_921F36A0 with bit 0x20 or 0x40 (and not 8 / 0x10): the aspect kept at the scale that covers the
            // element (the larger of the two), 0x40 centred, 0x20 at the top left; the image's rectangle (+0x20)
            // clamped to the element, so what lies outside it is not drawn (the Guide sharing app's imgFacebookIcon,
            // SizeMode 64, a 64 x 64 picture in 24 x 24).
            const float s = std::max(w / iw, h / ih);
            dw = iw * s;
            dh = ih * s;
            if (sizeMode & 0x40)
            {
                x = (w - dw) / 2;
                y = (h - dh) / 2;
            }
            placedX_ = x, placedY_ = y, placedW_ = dw, placedH_ = dh;
            placed_ = true;
            if (dw > w + 0.01f || dh > h + 0.01f)
            {
                const float sx0 = std::max(0.0f, -x / s), sy0 = std::max(0.0f, -y / s);
                const float sx1 = std::min(iw, (w - x) / s), sy1 = std::min(ih, (h - y) / s);
                const Affine part = Affine::Scale(s, s).Then(Affine::Translate(x, y)).Then(world);
                Rgba tint = ArgbToRgba(renderFactor_);
                tint.a *= opacity;
                canvas.DrawImagePart(*image, sx0, sy0, sx1, sy1, part, tint, clip);
                return;
            }
        }
        else if (sizeMode & (8 | 16))
        {
            const float s = std::min(w / iw, h / ih);
            dw = iw * s;
            dh = ih * s;
            if (sizeMode & 16)
            {
                x = (w - dw) / 2;
                y = (h - dh) / 2;
            }
        }
        else if (sizeMode & 2)
        {
            x = (w - iw) / 2;
            y = (h - ih) / 2;
        }
        placedX_ = x, placedY_ = y, placedW_ = dw, placedH_ = dh;
        placed_ = true;
    placedDone:
        Affine toDevice = Affine::Scale(dw / iw, dh / ih).Then(Affine::Translate(x, y)).Then(world);
        // On the HUD's unit grid (Canvas::SetUnitGrid) an axis-aligned image's edges fall on whole units: the first
        // unit column / row whose centre it covers, ceil(edge - 0.5), up to the same for its far edge.
        if (const Affine* grid = canvas.UnitGrid(); grid && toDevice.b == 0 && toDevice.c == 0)
        {
            const Affine toUnits = grid->Inverse();
            const Vec2 p0 = toUnits.Apply(toDevice.Apply({ 0, 0 })), p1 = toUnits.Apply(toDevice.Apply({ iw, ih }));
            const float x0 = std::ceil(p0.x - 0.5f), x1 = std::ceil(p1.x - 0.5f);
            const float y0 = std::ceil(p0.y - 0.5f), y1 = std::ceil(p1.y - 0.5f);
            if (x0 == x1 || y0 == y1)
                return; // no unit's centre inside: the console's target draws nothing
            toDevice = Affine::Scale((x1 - x0) / iw, (y1 - y0) / ih).Then(Affine::Translate(x0, y0)).Then(*grid);
        }
        Rgba tint = ArgbToRgba(renderFactor_);
        tint.a *= opacity;
        canvas.DrawImage(*image, toDevice, tint, clip);
    }

    void Element::RenderNineGrid(Assets& assets, Surface& canvas, const Affine& world, float opacity,
                                 const ClipRect& clip)
    {
        const Image* image = assets.LoadImage(GetString("TextureFileName"), basePackage_);
        if (!image)
            return;
        // XuiNineGridElement::BuildVerts: columns 0, L, w-R, w over texture u 0, L, tw-R, tw (rows alike); the
        // corners keep their texel size.
        const float w = Width(), h = Height(), tw = float(image->width), th = float(image->height);
        const float L = float(GetInt("LeftOffset", 0)), T = float(GetInt("TopOffset", 0));
        const float R = float(GetInt("RightOffset", 0)), B = float(GetInt("BottomOffset", 0));
        const float xs[4] = { 0, L, w - R, w }, us[4] = { 0, L, tw - R, tw };
        const float ys[4] = { 0, T, h - B, h }, vs[4] = { 0, T, th - B, th };
        const bool noCenter = GetBool("NoCenter", false);
        Rgba tint = ArgbToRgba(renderFactor_);
        tint.a *= opacity;
        for (int j = 0; j < 3; j++)
            for (int i = 0; i < 3; i++)
            {
                if (noCenter && i == 1 && j == 1)
                    continue;
                const float cw = xs[i + 1] - xs[i], ch = ys[j + 1] - ys[j];
                const float uw = us[i + 1] - us[i], vh = vs[j + 1] - vs[j];
                if (cw <= 0 || ch <= 0 || uw <= 0 || vh <= 0)
                    continue;
                // Texel (u, v) of this slice -> element space -> device.
                const Affine slice = Affine::Translate(-us[i], -vs[j])
                    .Then(Affine::Scale(cw / uw, ch / vh))
                    .Then(Affine::Translate(xs[i], ys[j]))
                    .Then(world);
                canvas.DrawImagePart(*image, us[i], vs[j], us[i + 1], vs[j + 1], slice, tint, clip);
            }
    }

    int Element::MeasureText(Assets& assets, const std::u16string& text) const
    {
        const std::string typeface = GetString("Font"); // the text's typeface (XuiRegisterTypeface's name)
        Font& font = assets.TypefaceFont(typeface);
        const float pixelsPerEm = GetFloat("PointSize", 14.0f) * 96.0f / 72.0f * GetFloat("TextScale", 1.0f);
        const bool bold = (uint32_t(GetInt("TextStyle", 0)) & 4) != 0; // TextStyle 4: bold (Font::PixelAdvance)
        int widest = 0;
        for (size_t at = 0; at <= text.size();)
        {
            size_t end = at;
            while (end < text.size() && text[end] != u'\r' && text[end] != u'\n')
                end++;
            size_t last = end;
            while (last > at && (text[last - 1] == u' ' || text[last - 1] == 0x3000))
                last--;
            int w = 0;
            for (size_t i = at; i < last; i++)
            {
                Font& f = assets.FontFor(typeface, text[i]);
                w += f.PixelAdvance(f.GlyphIndex(text[i]), pixelsPerEm, bold);
            }
            widest = std::max(widest, w);
            if (end < text.size() && text[end] == u'\r')
                end++;
            at = end + 1;
        }
        return widest;
    }

    std::vector<Element::TextLine> Element::BreakLines(Assets& assets, const std::u16string& text, uint32_t style,
                                                      int width, float pixelsPerEm,
                                                      const std::string* typefaceOverride) const
    {
        const std::string typeface = typefaceOverride ? *typefaceOverride : GetString("Font");
        auto advance = [&](char16_t c) {
            Font& f = assets.FontFor(typeface, c);
            return f.PixelAdvance(f.GlyphIndex(c), pixelsPerEm, (style & 4) != 0); // XUI's (Font::PixelAdvance)
        };
        auto isSpace = [](char16_t c) { return c == u' ' || c == 0x3000; };

        // Lines (XUIFONT::GetLine): fill up to the width; break at the last space (or after a hyphen: SetHyphenBreaks),
        // else mid-word;
        // NO_WORDWRAP cuts the line (truncated); trailing spaces do not count.
        std::vector<TextLine> lines;
        const bool noWrap = style & 0x10, singleLine = style & 0x20;
        const bool hyphens = g_hyphenBreaks;
        size_t at = 0;
        while (at < text.size())
        {
            size_t i = at;
            int w = 0;
            while (i < text.size() && text[i] != u'\r' && text[i] != u'\n')
            {
                const int a = advance(text[i]);
                if (w + a > width)
                    break;
                w += a;
                i++;
            }
            TextLine line{ at, i - at, w, false };
            size_t next = i;
            if (i < text.size() && text[i] != u'\r' && text[i] != u'\n')
            {
                if (noWrap)
                {
                    line.truncated = true;
                    while (next < text.size() && text[next] != u'\r' && text[next] != u'\n')
                        next++;
                }
                else if (!isSpace(text[i]))
                {
                    size_t b = i;
                    int bw = w;
                    while (b > at && !isSpace(text[b - 1]) && !(hyphens && text[b - 1] == u'-'))
                    {
                        b--;
                        bw -= advance(text[b]);
                    }
                    if (b > at)
                    {
                        line.count = b - at;
                        line.width = bw;
                        next = b;
                    }
                }
                while (next < text.size() && isSpace(text[next]))
                    next++;
            }
            if (next < text.size() && text[next] == u'\r')
                next++;
            if (next < text.size() && text[next] == u'\n')
                next++;
            while (line.count > 0 && isSpace(text[line.start + line.count - 1]))
            {
                line.width -= advance(text[line.start + line.count - 1]);
                line.count--;
            }
            lines.push_back(line);
            if (singleLine || next == at)
                break;
            at = next;
        }
        // Blank lines at the end take no room: a text ending in a line break and spaces (PartySettings.xur's "Party
        // Status\n    ") is centred as its one line (owner's capture "party settings party chat.png").
        while (lines.size() > 1 && lines.back().count == 0)
            lines.pop_back();
        return lines;
    }

    std::u16string Element::PresentedText()
    {
        if (className_ == "XuiText")
            return Utf16(GetString("Text"));
        if (className_ != "XuiTextPresenter")
            return {};
        if (!text.empty())
            return text;
        Element* control = Control();
        if (!control)
            return {};
        const int64_t association = GetInt("DataAssociation", 0);
        return association > 0 && association < kDataSlots ? control->dataText[association] : control->text;
    }

    void Element::RenderText(Assets& assets, Surface& canvas, const Affine& world, float opacity, const ClipRect& clip,
                             const std::u16string& text)
    {
        if (text.empty())
            return;
        const std::string typeface = GetString("Font");
        Font& font = assets.TypefaceFont(typeface);
        uint32_t style = uint32_t(GetInt("TextStyle", 0));
        // A multiline XuiEdit breaks its text into lines itself (XuiEditElement::GetTextBreaks) at the width of its
        // text area, whatever its presenter's wrapping style.
        if (Element* control = Control(); control && control->className_ == "XuiEdit" &&
            control->GetBool("Multiline", false))
            style &= ~0x30u;
        const float pointSize = GetFloat("PointSize", 14.0f);
        const int lineAdjust = int(GetInt("LineSpacingAdjust", 0));
        const uint32_t factor = renderFactor_;
        // An XuiText without a TextColor is black (1888's "xbox 360" setup tab, blade_5_txt, the only one: dark at
        // its 0.5 opacity on the recompiled console's capture); presenters keep white.
        const uint32_t defaultColor = className_ == "XuiText" ? 0xFF000000 : 0xFFFFFFFF;
        Rgba color = ArgbToRgba(MulColor(GetColor("TextColor", defaultColor), factor));
        color.a *= opacity;
        Rgba shadow = ArgbToRgba(MulColor(GetColor("DropShadowColor", 0xFF000000), factor));
        shadow.a *= opacity;

        // XUI lays text out in the element's own units (XUIFONT::DrawText works on an integer rectangle, with the
        // font at its point size in those units: points at 96 dpi), then the render transform maps the glyph quads to
        // the target, so advances and line positions are whole units of the scene (1.5 pixels at 720p).
        const int width = int(Width()), bottom = int(Height());
        const float pixelsPerEm = pointSize * 96.0f / 72.0f * GetFloat("TextScale", 1.0f);
        const float unit = pixelsPerEm / float(font.UnitsPerEm());
        const bool boldFont = (style & 4) != 0; // a bold font's taller line and lower baseline (font.h BoldExtra)
        const float ascent = float(font.AscentFor(boldFont)) * unit;
        const int height = int(std::ceil(font.LineHeight(pixelsPerEm, boldFont))); // ceil(LH): XuiGetFontHeight 0x92225D90
        const int spacing = lineAdjust < -height ? 0 : height + lineAdjust;
        if (width <= 0)
            return;
        auto advance = [&](char16_t c) {
            Font& f = assets.FontFor(typeface, c);
            return f.PixelAdvance(f.GlyphIndex(c), pixelsPerEm, (style & 4) != 0); // XUI's (Font::PixelAdvance)
        };
        const std::vector<TextLine> lines = BreakLines(assets, text, style, width, pixelsPerEm);

        // Glyphs are rasterised at their size on the target (the glyph cache holds them at the device size) and
        // drawn as bilinear-filtered quads at the pen's position mapped to the target, which may fall between
        // pixels; the cache keeps an empty texel around each glyph. (Checked against the owner's captures: the
        // layout in scene units with glyphs at the device size matches them to within 0.6 pixel.)
        const float scale = std::sqrt(std::abs(world.a * world.d - world.b * world.c));
        // An XuiEdit's text scrolls: its last line is cut at the edit's bottom (Test Media Connection's More Info on
        // the recompiled console), where 1888's other text draws whole lines only. 17559 (dash.xex FUN_922281A0's
        // glyph loop, 0x92228640..: each glyph quad above the rectangle's top or below its bottom is cut there, its
        // texture coordinates trimmed alike, one wholly outside skipped): every text is cut to its box's rows, so a
        // line whose top is inside the box shows only that part (the content explorer's filter slots: "show me\rall
        // games" in a 26-unit box at 25-unit spacing shows the first line, the second's top row only).
        const Element* owner = Control();
        const bool scrolling = owner && owner->className_ == "XuiEdit";
        ClipRect lineClip = clip;
        if ((scrolling || g_textAlignment17559) && world.b == 0.0f && world.c == 0.0f)
        {
            lineClip.y1 = std::min(lineClip.y1, int(std::ceil(world.Apply({ 0.0f, float(bottom) }).y)));
            if (g_textAlignment17559)
                lineClip.y0 = std::max(lineClip.y0, int(std::floor(world.Apply({ 0.0f, 0.0f }).y)));
        }
        auto drawGlyph = [&](char16_t c, int penX, int lineTop, Rgba tint, float offset) {
            Font& f = assets.FontFor(typeface, c);
            const GlyphBitmap& g = f.Rasterize(f.GlyphIndex(c), pixelsPerEm / float(f.UnitsPerEm()) * scale, 0.0f, 0.0f);
            if (g.width == 0)
                return;
            const Image& image = GlyphImage(g);
            // The glyph's pixels follow the element's rotation (the Guide's blade labels are turned 90 degrees): its
            // upright device-size bitmap goes through the world transform's rotation (the scale is in the raster).
            const Vec2 p = world.Apply({ float(penX) + offset, float(lineTop) + ascent + offset });
            const Affine turn{ world.a / scale, world.b / scale, world.c / scale, world.d / scale, p.x, p.y };
            canvas.DrawImage(image, Affine::Translate(float(g.left - 1), float(g.top - 1)).Then(turn), tint, lineClip);
        };

        // Vertical alignment (17559's XUI text draw: dash.xex FUN_922281A0 0x922282B8-0x92228350, the same code in XAM
        // 17559 at 0x81793ADC): with bit 0x08000000 (bottom) or 0x1000 (centre), y0 = max(LineSpacingAdjust,
        // -ceil(LH)) - lines x spacing + box height - 1, halved (toward 0) for centre, then at least 0. XAM 1888
        // (0x8193CD54; SetTextAlignment17559(false)) knows centre only: (max(..) - lines x spacing + height) / 2.
        // Otherwise the first line is at the top.
        int y = 0;
        if (!g_textAlignment17559)
        {
            if (style & 0x1000)
                y = (std::max(lineAdjust, -height) - int(lines.size()) * spacing + bottom) / 2;
        }
        else if (style & 0x08001000)
        {
            int y0 = std::max(lineAdjust, -height) - int(lines.size()) * spacing + bottom - 1;
            if (style & 0x1000)
                y0 /= 2;
            y = std::max(y0, 0);
        }
        // 1888: only lines that fit whole are drawn (after the first): its Initial Setup Complete shows three lines of
        // its four-line congratulations in its 99-unit label (the recompiled console's capture). 17559 (dash.xex
        // FUN_922281A0's line loop): after each line the top moves down by the spacing and the loop stops once the
        // box's bottom is above it, so a line draws while its top is inside the box (the sign-in screen's 77-unit
        // "Create / Profile" header, 24 point, two lines).
        for (const TextLine& line : lines)
        {
            if (y > bottom || (!g_textAlignment17559 && !scrolling && y > 0 && y + height > bottom))
                break;
            std::u16string chars = text.substr(line.start, line.count);
            int lineWidth = line.width;
            if (line.truncated && (style & 0x4000)) // ellipsis
            {
                const int dots = advance(0x2026);
                while (!chars.empty() && lineWidth > width - dots)
                {
                    lineWidth -= advance(chars.back());
                    chars.pop_back();
                }
                chars += char16_t(0x2026);
                lineWidth += dots;
            }
            int x = 0;
            if (style & 0x400)
                x = (width - lineWidth) / 2;
            else if (style & 0x200)
                x = width - lineWidth;
            // The edit's formatted run (XuiEditSetTextFormatInfo): its characters over the run's brush, in its colour.
            // INFER: the brush covers each character's advance and the line's height (XUI's run draw is not read).
            const TextFormat* run = owner && owner->textFormat.on ? &owner->textFormat : nullptr;
            Rgba runColor{}, runBack{};
            if (run)
            {
                runColor = ArgbToRgba(MulColor(run->textColor, factor));
                runColor.a *= opacity;
                runBack = ArgbToRgba(MulColor(run->backColor, factor));
                runBack.a *= opacity;
            }
            for (size_t i = 0; i < chars.size(); i++)
            {
                const char16_t c = chars[i];
                const size_t at = line.start + i;
                const bool inRun = run && at >= run->start && at < run->start + run->length;
                if (inRun)
                {
                    const float x0 = float(x), x1 = float(x + advance(c)), y0 = float(y), y1 = float(y + height);
                    Paint paint;
                    paint.color = runBack;
                    canvas.FillPaint({ world.Apply({ x0, y0 }), world.Apply({ x1, y0 }), world.Apply({ x1, y1 }),
                                       world.Apply({ x0, y1 }) },
                                     paint, lineClip);
                }
                if (style & 1)
                    drawGlyph(c, x, y, shadow, 1.0f);
                drawGlyph(c, x, y, inRun ? runColor : color, 0.0f);
                x += advance(c);
            }
            y += spacing;
        }
    }
}

#pragma once

// The XUI HTML element (XuiHtmlElement) as 17559 dash.xex's statically linked XuiHtml library lays it out and draws it
// (registered by XuiHtmlRegister 0x92240A30; its code 0x922390D8 .. 0x922478D0). See html.cpp for the rules and their
// addresses. Element::RenderHtml (html.cpp) draws an XuiHtmlElement from its Text property (CXuiHtmlElement::_SetText
// 0x92245590: XuiObjectSetProperty "Text"; ours: Element::SetString("Text", utf8)).

namespace xui
{
    struct GlyphBitmap;
    struct Image;

    // The parsed and laid-out HTML of one XuiHtmlElement (html.cpp), cached on the element.
    struct HtmlDocument;

    // A glyph bitmap as a texture with an empty texel around it (element.cpp's glyph cache), shared with the HTML
    // text draw.
    const Image& GlyphTexture(const GlyphBitmap& g);
}

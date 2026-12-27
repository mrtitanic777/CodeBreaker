// app/Posix/desktop_libraries.hpp -- the desktop's libraries (X11, Cairo, Pango), taken when a window or a picture of it is made.
//
// They are opened by name, not linked: CodeBreaker's commands work on a computer without a desktop, where these are not installed. Each function
// is called through the table under its own name, `cairo.fill(cr)` is cairo_fill. Only app/Posix/window_*.cpp include this.
#pragma once

#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xresource.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <cairo-xlib.h>
#include <pango/pangocairo.h>

// (X11's macros with everyday names, which the window's own enums have too; what is left is their value)
#undef None
#undef Always
#undef Success
#undef Status
#undef Bool

namespace cb::app::window {

#define CB_CAIRO_FUNCTIONS(F) \
    F(create) F(destroy) F(status) F(scale) F(save) F(restore) F(new_path) F(new_sub_path) F(move_to) F(line_to) F(curve_to) F(arc) F(rectangle) F(close_path) F(fill) \
    F(stroke) F(clip) F(paint) F(paint_with_alpha) F(set_source_rgba) F(set_source_surface) F(set_line_width) F(set_dash) F(set_operator) F(set_antialias) F(push_group) \
    F(pop_group_to_source) F(translate) F(image_surface_create) F(image_surface_get_data) F(image_surface_get_stride) F(surface_destroy) F(surface_status) F(surface_flush) \
    F(surface_write_to_png) F(xlib_surface_create) F(xlib_surface_set_size) F(font_options_create) F(font_options_destroy) F(font_options_set_antialias) \
    F(font_options_set_hint_style) F(font_options_set_hint_metrics)

#define CB_PANGO_FUNCTIONS(F) \
    F(font_description_new) F(font_description_free) F(font_description_set_family) F(font_description_set_absolute_size) F(font_description_set_weight) F(layout_new) \
    F(layout_set_text) F(layout_set_font_description) F(layout_set_width) F(layout_set_ellipsize) F(layout_set_wrap) F(layout_set_alignment) F(layout_set_attributes) \
    F(layout_get_extents) F(context_list_families) F(font_family_get_name) F(attr_list_new) F(attr_list_insert) F(attr_list_unref) \
    F(attr_foreground_new) F(attr_foreground_alpha_new) F(attr_weight_new) F(cairo_font_map_get_default) F(cairo_context_set_font_options) F(font_map_create_context) \
    F(cairo_update_context) F(cairo_show_layout)

#define CB_X11_FUNCTIONS(F) \
    F(OpenDisplay) F(CloseDisplay) F(SetErrorHandler) F(InternAtom) F(GetAtomName) F(CreateColormap) F(CreateWindow) F(DestroyWindow) F(MapWindow) F(StoreName) F(SetClassHint) \
    F(SetWMNormalHints) F(SetWMProtocols) F(SetWMHints) F(ChangeProperty) F(DeleteProperty) F(GetWindowProperty) F(SelectInput) F(NextEvent) F(Pending) F(Flush) F(Sync) \
    F(SendEvent) F(IconifyWindow) F(RaiseWindow) F(GrabPointer) F(UngrabPointer) F(GrabKeyboard) F(UngrabKeyboard) F(TranslateCoordinates) F(QueryPointer) F(QueryTree) F(CreateFontCursor) F(DefineCursor) \
    F(FreeCursor) F(SetSelectionOwner) F(GetSelectionOwner) F(ConvertSelection) F(MatchVisualInfo) F(OpenIM) F(CloseIM) F(CreateIC) F(DestroyIC) F(SetICFocus) F(UnsetICFocus) \
    F(FilterEvent) F(SetLocaleModifiers) F(LookupKeysym) F(LookupString) F(ResizeWindow) F(MoveWindow) F(CheckTypedWindowEvent) F(Free) F(ClearArea) F(GetWindowAttributes)

struct CairoLibrary {
#define CB_TAKE(name) decltype(&::cairo_##name) name = nullptr;
    CB_CAIRO_FUNCTIONS(CB_TAKE)
#undef CB_TAKE
};
struct PangoLibrary {
#define CB_TAKE(name) decltype(&::pango_##name) name = nullptr;
    CB_PANGO_FUNCTIONS(CB_TAKE)
#undef CB_TAKE
    decltype(&::g_object_unref) unref = nullptr;
    decltype(&::g_free) free = nullptr;
};
struct X11Library {
#define CB_TAKE(name) decltype(&::X##name) name = nullptr;
    CB_X11_FUNCTIONS(CB_TAKE)
#undef CB_TAKE
    decltype(&::Xutf8LookupString) utf8_lookup = nullptr;
    decltype(&::XkbSetDetectableAutoRepeat) detectable_repeat = nullptr;
};

// nullptr: not on this computer.
const CairoLibrary* cairo_library();
const PangoLibrary* pango_library();
const X11Library* x11_library();

}  // namespace cb::app::window

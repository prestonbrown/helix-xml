/**
 * @file lv_xml_px_scale.h
 *
 * A UI scale for the pixel lengths an XML file writes as literal numbers.
 *
 * A consuming app that draws its UI larger than authored (a high-DPI panel, a
 * user's "UI size" setting) scales its own consts before it registers them. A
 * literal written straight into an attribute (`width="240"`,
 * `style_pad_all="12"`, `<style radius="8"/>`) never passes through a const, so
 * the engine scales it here as the element or style is parsed. Which attributes
 * hold a length is decided by the attribute's meaning, from one table
 * (lv_xml_px_scale.c), never from the value: an opacity, a count, a flex-grow
 * factor, an angle, a font or a color is a number too.
 *
 * A value reached through `#const` or `$prop` is not a literal here: consts are
 * the app's to scale, and a prop's value was scaled where it was written. A
 * number written into a component's prop scales when the component's view uses
 * that prop as a length (directly, or through a nested component's prop), and a
 * prop default written as a literal is scaled where it is substituted.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef LV_XML_PX_SCALE_H
#define LV_XML_PX_SCALE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * Maps an authored length in pixels to the length to draw.
 * @param authored_px   the number as written in the XML
 * @return              the scaled length
 */
typedef int32_t (*lv_xml_px_scale_cb_t)(int32_t authored_px);

/**
 * Set the scale every literal length goes through as XML is parsed. NULL (the
 * default) draws lengths as written. Widgets and styles already built keep the
 * lengths they were built with.
 * @param cb    the scale, or NULL
 */
void lv_xml_set_px_scale(lv_xml_px_scale_cb_t cb);

/**
 * Whether a scale is set (lv_xml_set_px_scale() with a non-NULL callback).
 */
bool lv_xml_px_scale_active(void);

/**
 * Whether an element attribute holds a pixel length: `width`, `height`, `x`,
 * `y`, `ext_click_area`, or a `style_<prop>` (with or without a `-selector` suffix) whose
 * property is a length.
 * @param attr_name     the attribute name as written on the element
 */
bool lv_xml_attr_is_length(const char * attr_name);

/**
 * Whether a property in a `<style>` element (written without `style_`) is a
 * pixel length.
 * @param prop_name     the property name, e.g. "pad_all"
 */
bool lv_xml_style_prop_is_length(const char * prop_name);

/**
 * The value to apply for a literal @p value of a length: the scaled number
 * written into @p buf, or @p value itself when no scale is set, the value is
 * not a bare integer (a percentage, `content`, a `#const`, a `$prop`), it is
 * 0, or it is a "round as possible" sentinel of 9999 or more (a pill radius).
 * The caller decides that the attribute is a length.
 * @param value     the literal as written
 * @param buf       storage for the scaled text
 * @param buf_size  size of @p buf; 16 bytes holds any int32_t
 * @return          @p value or @p buf
 */
const char * lv_xml_scale_px_literal(const char * value, char * buf, size_t buf_size);

#ifdef __cplusplus
} /*extern "C"*/
#endif

#endif /*LV_XML_PX_SCALE_H*/

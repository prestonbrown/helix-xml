/**
 * @file lv_xml_strict_private.h
 *
 * Engine-side half of strict bindings (lv_xml_strict.h).
 *
 * Every parse that builds widgets makes its parser state the ACTIVE one for
 * its duration (lv_xml_strict_enter / lv_xml_strict_leave, nesting like the
 * parses do), and each element it builds names itself on that state
 * (lv_xml_strict_set_element). lv_xml_get_subject() and lv_xml_get_event_cb()
 * call lv_xml_strict_report() on a miss; it reads the active state to say
 * which component, element and attribute the missing name came from.
 *
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 356C LLC
 */

#ifndef LV_XML_STRICT_PRIVATE_H
#define LV_XML_STRICT_PRIVATE_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lv_xml_strict.h"
#if LV_USE_XML

#include "lv_xml_parser.h"

/**
 * Make @p state the active parse.
 * @return the previously active state, to hand back to lv_xml_strict_leave()
 */
lv_xml_parser_state_t * lv_xml_strict_enter(lv_xml_parser_state_t * state);

/** Restore the parse that was active before the matching lv_xml_strict_enter(). */
void lv_xml_strict_leave(lv_xml_parser_state_t * prev);

/**
 * Name the element @p state is building. @p attrs is borrowed and must stay
 * valid until the next call; pass NULL for both once the element is done.
 */
static inline void lv_xml_strict_set_element(lv_xml_parser_state_t * state, const char * element,
                                             const char ** attrs)
{
    state->strict_element = element;
    state->strict_attrs = attrs;
}

/**
 * Report a lookup of @p name that found nothing.
 * @return true when it was reported as an unresolved XML reference, so the
 *         caller's own warning is redundant; false when strict bindings are
 *         off or the name is not one the current element wrote, in which case
 *         the caller logs exactly what it always has.
 */
bool lv_xml_strict_report(lv_xml_unresolved_kind_t kind, const char * name);

#endif /* LV_USE_XML */

#ifdef __cplusplus
} /*extern "C"*/
#endif

#endif /*LV_XML_STRICT_PRIVATE_H*/

/**
 * @file lv_xml_strict.h
 *
 * Strict bindings: report an XML reference to a subject or event callback
 * that is not registered when the XML is parsed.
 *
 * The engine resolves `bind_text="name"`, `subject="name"`, `cond="a or b"`,
 * `callback="name"` and every other by-name reference ONCE, while it builds
 * the widget. A name that is not registered at that moment leaves the widget
 * unbound for its whole life. With strict bindings off (the default) that is a
 * one-line warning that names only the missing name. With it on, each such
 * reference is:
 *
 *   - logged at ERROR with the component, element, attribute and name, or
 *     handed to the callback set with lv_xml_set_unresolved_cb() instead,
 *   - counted, so a test can assert that a build of some UI left nothing
 *     unbound (lv_xml_get_unresolved_count()).
 *
 * Only references the XML wrote are judged: the missing name must be, or
 * appear as an identifier in, an attribute value of the element being built.
 * A widget's C++ code probing a name of its own (an optional app subject, a
 * runtime lookup outside any parse) keeps the plain warning, except that a
 * lookup C++ makes while building an element is attributed to that element
 * whenever the name also appears in one of its attribute values.
 *
 * Strict bindings change reporting only. The widget is built exactly as it is
 * with the switch off; nothing is bound late.
 *
 * SPDX-License-Identifier: MIT
 * SPDX-FileCopyrightText: 2026 356C LLC
 */

#ifndef LV_XML_STRICT_H
#define LV_XML_STRICT_H

#ifdef __cplusplus
extern "C" {
#endif

/*********************
 *      INCLUDES
 *********************/
#include <lvgl.h>
#include "lv_xml_types.h"
#if LV_USE_XML

/*********************
 *      DEFINES
 *********************/

/** The switch's value before any lv_xml_set_strict() call. */
#ifndef LV_XML_STRICT_BINDINGS_DEFAULT
#define LV_XML_STRICT_BINDINGS_DEFAULT 0
#endif

/**********************
 *      TYPEDEFS
 **********************/

typedef enum {
    LV_XML_UNRESOLVED_SUBJECT,
    LV_XML_UNRESOLVED_EVENT_CB,
} lv_xml_unresolved_kind_t;

/** One unresolved reference. Every string is borrowed for the duration of the
 *  callback only. */
typedef struct {
    lv_xml_unresolved_kind_t kind;
    const char * component;   /**< component (file) being built, or "?" */
    const char * element;     /**< the element as written, e.g. "lv_label" */
    const char * attribute;   /**< the attribute that names it, e.g. "bind_text" */
    const char * value;       /**< that attribute's value after `$prop` substitution */
    const char * name;        /**< the subject or callback name that was not found */
} lv_xml_unresolved_t;

/** @return true when the report was taken; false makes the engine log its
 *  own ERROR line instead, so a declining callback never swallows it */
typedef bool (*lv_xml_unresolved_cb_t)(const lv_xml_unresolved_t * info, void * user_data);

/**********************
 * GLOBAL PROTOTYPES
 **********************/

/**
 * Turn strict bindings on or off. Survives lv_xml_deinit().
 * @param en    true: report and count unresolved references
 */
void lv_xml_set_strict(bool en);

/** @return whether strict bindings are on */
bool lv_xml_get_strict(void);

/**
 * Receive each unresolved reference instead of the engine's ERROR log line.
 * Called only while strict bindings are on. Survives lv_xml_deinit().
 * @param cb            the callback, or NULL to log through LV_LOG_ERROR
 * @param user_data     passed back to `cb`
 */
void lv_xml_set_unresolved_cb(lv_xml_unresolved_cb_t cb, void * user_data);

/** @return unresolved references reported since the last reset */
uint32_t lv_xml_get_unresolved_count(void);

/** Set the unresolved-reference count back to zero. */
void lv_xml_reset_unresolved_count(void);

#endif /* LV_USE_XML */

#ifdef __cplusplus
} /*extern "C"*/
#endif

#endif /*LV_XML_STRICT_H*/

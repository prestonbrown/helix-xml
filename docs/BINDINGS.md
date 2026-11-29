# Bindings and expressions

<!-- SPDX-License-Identifier: MIT -->

Reference for the reactive side of the engine: subjects, the binding elements
that observe them, and the expression language those bindings accept.

Everything here is engine behaviour and is pinned by `tests/cases/` — each
section names the file that covers it. Examples use plain LVGL widgets
(`lv_obj`, `lv_label`) so they hold regardless of the widget set an application
registers on top.

## Subjects

A subject is an observable value. Declare them in a component's `<subjects>`
block:

```xml
<component>
  <subjects>
    <subject name="temp"      type="int"    value="0"/>
    <subject name="label"     type="string" value=""/>
    <subject name="ratio"     type="float"  value="0.0"/>
    <subject name="accent"    type="color"  value="0xff0000"/>
  </subjects>
  …
</component>
```

`int` and `string` are upstream LVGL's set; `float` and `color` are additions
here. A single-tag `<subject name= type= value=>` form is the documented one;
upstream's tag-per-type spelling (`<int name=…/>`) also parses.

Subjects declared in a component live in **that component's scope**. A subject
the host application registers before any component loads is global and visible
everywhere. Covered by `test_subject_decl.c`, `test_subject_provenance.c`.

### String subjects need a caller-owned buffer

A string subject does not allocate. Whatever the host passes at registration is
the storage, and it must outlive every binding that reads it — a stack buffer
is a use-after-free waiting for the next observer notification.

## Binding elements

All of these are children of the widget they act on.

| Element | Acts on | Comparison form | Expression form |
|---|---|---|---|
| `bind_flag_if_eq`, `…_not_eq`, `…_gt`, `…_ge`, `…_lt`, `…_le` | an `lv_obj` flag | ✅ | — |
| `bind_flag_if` | an `lv_obj` flag | — | ✅ `cond=` |
| `bind_state_if_eq` … | an `lv_state_t` | ✅ | — |
| `bind_state_if` | an `lv_state_t` | — | ✅ `cond=` |
| `bind_style_if_eq` … | a named style | ✅ | — |
| `bind_style_if` | a named style | — | ✅ `cond=` |

The not-equal suffix is spelled **`_not_eq`**, not `_ne` — `_ne` is the *expression*
operator (`a ne b`), and the two are not interchangeable. An element named
`bind_flag_if_ne` does not exist and is silently not recognised.

`invert="true"` on the expression forms flips the mapping — apply when the
condition is **false**. That is the shape most `flag="hidden"` bindings want,
since the markup usually wants to read as "show when …".

```xml
<lv_obj>
  <bind_flag_if cond="error or temp gt threshold" flag="hidden" invert="true"/>
  <lv_label text="ALARM"/>
</lv_obj>
```

Covered by `test_cond_binds.c`.

### The flag binds are two-way

This is the rule that surprises people, so it is stated plainly:

> A binding that does not match does not abstain. It applies the **opposite**
> outcome.

`subject="can" flag="hidden" ref_value="0"` reads like "hide when `can` is 0".
It is not a one-way rule: when `can` is anything else the binding actively
**removes** `hidden` — including a `hidden="true"` the markup itself asked for.

Pinned by `test_a_non_matching_flag_bind_removes_the_flag_rather_than_abstaining`
in `test_cond_binds.c`.

### Several bindings on one property OR together

A widget may carry more than one reason to be disabled, or hidden. Put each
reason in its own binding: they compose, and the property is applied while **any**
of them holds.

```xml
<!-- Disabled while a job holds the machine, or while a controls operation is
     already running, and enabled only when neither holds. -->
<bind_state_if_eq subject="job_holds_machine" state="disabled" ref_value="1"/>
<bind_state_if_eq subject="controls_operation_in_progress" state="disabled" ref_value="1"/>
```

The two families mix freely - an expression binding and a comparison binding on
one property compose the same way - and the result does not depend on which
subject notified last. Composition is per widget and per property: bindings on
different states, on a state versus a flag, or on two widgets, never see each
other.

What OR does **not** give you is the conjunction. Two bindings never AND; a
condition that needs one is one expression:

```xml
<!-- "Hide unless BOTH can and dirty" - as two bindings this would hide when
     EITHER wanted to. -->
<bind_flag_if cond="can and dirty" flag="hidden" invert="true"/>
```

Pinned by `test_bind_compose.c`, which drives every pair in both notify orders.

## Dropdown bindings

| Attribute | Direction |
|---|---|
| `bind_value="int_subject"` | two-way: the selection and the subject follow each other |
| `bind_selected="int_subject"` | one-way: the subject drives the selection |
| `bind_options="string_subject"` | one-way: the subject's text, one option per line, is the list |

A new option list keeps the current selection when it still names a row, so
refreshing the list does not move a `bind_value` subject. An empty subject
name on `bind_selected` or `bind_options` means no binding. Covered by
`test_dropdown_binds.c`.

## The expression language

Available to every `cond=` and to `<subject_expr>`.

Operands are subject names and integer literals. Operators, loosest first:

| Precedence | Operators | Word forms |
|---|---|---|
| 1 | `or` | |
| 2 | `and` | |
| 3 | `==` `!=` `<` `<=` `>` `>=` | `eq` `ne` `lt` `le` `gt` `ge` |
| 4 | `+` `-` | |
| 5 | `*` `/` `%` | |
| 6 | `not`, unary `-` | |

Parentheses group. A bare subject name is truthy when non-zero.

Symbolic and word forms tokenize identically — `a && b` and `a and b` compile to
the same expression. `/` and `%` by zero **evaluate to `0` rather than
crashing**, with a warning on LVGL's log; an expression that silently reads as
`0` is usually a divide-by-zero worth finding.

**Prefer the word forms in XML.** `<`, `>` and `&&` need escaping as `&lt;`,
`&gt;` and `&amp;&amp;`, which is legal but unreadable:

```xml
<bind_flag_if cond="error or temp gt threshold" flag="hidden" invert="true"/>
<bind_flag_if cond="error &amp;&amp; temp &gt; threshold" flag="hidden"/>
```

`and` / `or` short-circuit. Covered by `test_expr.c`.

## `<subject_expr>` — a derived subject

```xml
<subjects>
  <subject name="error"     type="int" value="0"/>
  <subject name="temp"      type="int" value="0"/>
  <subject name="threshold" type="int" value="70"/>
  <subject_expr name="alarm" expr="error or temp gt threshold"/>
</subjects>
```

`alarm` is a real int subject that recomputes whenever any operand changes, and
anything that can bind a subject can bind it. It is registered in the scope of
the component that declares it.

### When each is resolved — the trap

`cond=` and `<subject_expr>` accept the same language, so choosing between them
looks like style. It is lifecycle, and the wrong choice fails **silently**:

| Construct | Resolved | Sees |
|---|---|---|
| `<subject_expr>` | when the **component is registered** | only subjects that exist at registration time |
| `cond=` | when the **view is created** | those, plus anything registered before the widget is built |

`<subject_expr>` resolves its operands once, at registration. An operand that
does not exist yet — typically a subject the host creates in a later
initialization pass — does not compile, and the derived subject is **never
registered**. Nothing errors; bindings that reference it simply never fire.

So:

- Operand registered before components load → either construct works.
- Operand registered after → **`cond=` only**, repeated at each site.
- View created before the operand is registered → neither works. Register the
  subject earlier; do not reach for a different binding.

Pinned by `test_a_forward_reference_to_a_later_subject_does_not_register` and
`test_subject_expr_with_an_uncompilable_expr_registers_nothing` in
`test_subject_expr.c`.

Reuse across several sites is **not** on its own a reason to pick
`<subject_expr>` — check when the operands are registered first.

## `<if>` / `<else>` — structural conditionals

```xml
<if cond="compact">
  <lv_label text="Short"/>
<else/>
  <lv_obj>…an expensive subtree…</lv_obj>
</if>
```

Only the matching branch is **built**. This is the difference from
`bind_flag_if … flag="hidden"`, which builds both and toggles visibility: cheap
for a light subtree, wasteful for an expensive one.

A cond that mentions a subject stays **live** — changing it tears down the built
branch and replays the other one, repeatedly, not once. So the choice against a
flag binding is about cost, not about reactivity:

- `<if>` — the branch is expensive to build (a whole card, a chart, an
  alternate layout), and it changes rarely. You pay a rebuild per flip.
- `bind_flag_if … flag="hidden"` — the subtree is cheap and the condition
  changes often. You pay for both branches once and then only toggle.

A cond may name the component's props as `$prop` or `${prop}`
(`<if cond="$editing eq 1">`). They are spliced in before the expression is
compiled, so a cond over props alone is static and each instance builds the
branch its own props ask for.

`<else/>` is optional: a false cond with no else builds nothing and still loads.
Covered by `test_if_else.c`, including
`test_reactive_cond_flips_the_built_branch_both_ways`.

## `<repeat>` — repeated fragments

```xml
<repeat count="4">
  <lv_label text="Slot $i"/>
</repeat>
```

`$i` is the zero-based index; `${…}` interpolates an expression over it. When
`count` names a subject rather than a literal, the fragment **rebuilds
reactively** as that subject changes.

`<repeat>` replaces the widget-creation loop only. Measured layout and data
population still belong in host code. Covered by `test_repeat.c`.

## Prop-driven visibility

`hidden_if_prop_eq`, `hidden_if_prop_not_eq` and `hidden_if_empty` hide a widget
based on a component **prop** rather than a subject, resolved at parse time. Use
them for structure that depends on how a component was instantiated — no subject
need be allocated for something that never changes after creation. An unset prop
falls back to its declared default.

Unlike the subject binds above, a prop hide is **decided once and never
reasserted** — it is not two-way, so it will not fight a later flag change the
way two subject binds fight each other. Covered by `test_prop_conditionals.c`
(`test_a_prop_pipe_hide_is_decided_once_and_never_reasserted`).

## Slots — where an instance's children go

A component declares slots in its `<api>`. Each names an object in its view
that hosts content supplied by whoever instantiates it:

```xml
<component>
  <api>
    <slot name="body" default="true"/>
    <slot name="footer" target="footer_row"/>
  </api>
  <view>
    <lv_label name="title" text="Title"/>
    <lv_obj name="body"><lv_label text="Nothing here"/></lv_obj>
    <lv_obj name="footer_row"/>
  </view>
</component>
```

`target` names the host object and defaults to the slot's own name. At most
one slot is `default`. `hide_empty="true"` keeps the host hidden until the slot receives
content, so an unused footer takes no room or flex gap.

Filling them:

```xml
<card>
  <lv_label text="Goes into body"/>
  <card-footer><lv_button/></card-footer>
  <bind_flag_if_eq subject="hide_card" flag="hidden" ref_value="1"/>
</card>
```

- **Object children go to the default slot.** Anything that creates an object
  (a widget, a component, the expansion of a `<repeat>` or `<if>`) lands in the
  default slot's host. With no default slot they land on the instance root, as
  they always did.
- **Elements stay on the instance.** `bind_*`, `event_cb`, `style` and the other
  `<widget>-<element>` processors act on the instance root wherever they sit.
- **`<component-slot>` fills a named slot.** Its children go to that slot's host. Its attributes style the host as they would an `<lv_obj>`
  (`<card-footer flex_flow="row" style_pad_all="#space_md">`); `name` is ignored, so
  the host keeps the name its component knows it by.
- **Default content.** Whatever the view puts in a host shows until the slot
  receives content, and is removed then.
- **`extends`.** A component whose view extends a slotted component fills the
  extended component's slots with its own view, and its instances inherit them
  unless it declares slots of its own.

Hosts are resolved once, when the instance is built and before any caller
content exists, so a target can only match the component's own object.

Host code reaches a slot with `lv_xml_component_get_slot(instance, "footer")`
(`NULL` for the default slot). It returns `NULL` for an object that is not an
instance of a component declaring that slot. Content added through it does not
remove default content.

A `<component-name>` tag for a name the component does not declare still fills
the view object of that name, with a warning to declare it; a name matching
nothing is reported as a missing slot. Covered by `test_slots.c`.

### Widgets written in C++

A widget registered with `lv_xml_register_widget()` has no `<api>` to declare a
slot in. Its create_cb names where its XML children go instead:

```c
static lv_obj_t * pager_child_host(lv_obj_t * pager, void * strip)
{
    lv_obj_t * tile = lv_obj_create(strip);   /* one tile per page */
    return tile;
}

static void * pager_create(lv_xml_parser_state_t * state, const char ** attrs)
{
    lv_obj_t * pager = lv_obj_create(lv_xml_state_get_parent(state));
    lv_obj_t * strip = lv_obj_create(pager);
    lv_xml_set_child_host(pager, pager_child_host, strip);
    return pager;
}
```

The callback runs once per object child, before the child is created, and
returns its parent; NULL keeps the child on the widget. It can return one fixed
object, or build a fresh one each time as above. Elements still act on the
widget, and grandchildren stay with their own parent. A slot whose target is
such a widget passes its content on through the callback, and filling it leaves
the widget's own objects in place. Only children the parser creates are routed:
`lv_xml_create(widget, ...)` and `lv_obj_create(widget)` from C++ are not. An
`<if>` or `<repeat>` that rebuilds calls the callback again for its new objects
and leaves whatever the callback built for the old ones. `ui_carousel` uses this
for its pages.

## Styles across parts

`parts="main,indicator,knob"` applies one style binding to several widget parts
in a single element, instead of one binding per part. Covered by
`test_style.c`.

## Failure modes

The engine prefers to skip a construct rather than abort a load, so most
mistakes surface as *nothing happening*:

| Symptom | Usual cause |
|---|---|
| A `<subject_expr>` subject does not exist | an operand was not registered when the component was registered — see the trap above |
| A binding never fires | it references a subject name that does not resolve in this scope |
| A widget is visible when it should not be | a binding on the same flag of an ancestor, which composition does not reach |
| `cond=` does not compile | an operand name is unknown at view-creation time |

Warnings are emitted through LVGL's log; raise its level when a binding appears
inert.

### Strict bindings

Every by-name reference (`bind_*=`, `subject=`, `cond=`, `expr=` on a
`<subject_expr>`, `<repeat count=>`, `callback=`) is resolved once, when the
widget is built. With the default settings a name that is not registered at that
moment logs `No subject was found with name "x".` (or `No event was found`) and
the widget stays unbound for good. Strict bindings make that miss precise and
countable:

```c
lv_xml_set_strict(true);                       /* or -DLV_XML_STRICT_BINDINGS_DEFAULT=1 */
lv_xml_set_unresolved_cb(my_cb, my_data);      /* optional; default is one LV_LOG_ERROR line */
lv_xml_reset_unresolved_count();
/* ... build UI ... */
assert(lv_xml_get_unresolved_count() == 0);
```

Each miss is then reported once, as `lv_xml_unresolved_t`: the kind (subject or
event callback), the component being built, the element, the attribute and its
value after `$prop` substitution, and the missing name. Without a callback it is
one ERROR line, as it is when the callback returns false:

```
Unresolved subject `x`: <lv_label bind_text="x"> in `my_card` is not bound
```

Only names the XML wrote are judged: the missing name has to be an attribute
value of the element being built, or an identifier inside one. A C++ widget
probing an optional name of its own, or any lookup outside a parse, keeps the
plain warning; but a lookup C++ makes while an element is built (in its
`create_cb` or `apply_cb`) is attributed to that element whenever the name also
appears in any of its attribute values. Strict bindings change reporting only,
never what gets built, and bind nothing late. The switch, callback and count
survive `lv_xml_deinit()`.
Covered by `test_strict_bindings.c`.

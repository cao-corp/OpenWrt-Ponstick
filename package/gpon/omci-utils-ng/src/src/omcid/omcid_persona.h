/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_persona.h — OUR omcid's PERSONAS (TASKS #672 requirement (1), #687; W1064; TASKS #694 / #695, W1091; TASKS
 * #734, W1189: what is IN FORCE of them is the resolved profile, omcid_profile.h — the rules R1-R6 there). PURE tier.
 *
 * WHY (user, 2026-11-03): "we want to pass as the oem equipment and the only way is lying so we should. From the OLT point
 * of view there should be no distinction we are not the oem Ont." To the OLT the module is the STOCK ONT the cloned serial's
 * maker names — results, masks, values, MIB shape, accept-and-store where the OEM's stack accepts — taken from its recording
 * or its firmware; the default policy (fake it) where no OEM evidence exists; stock2 last. The OWNER (omcid.json `persona`,
 * LuCI, the logger, the agent API) always sees what the module really does.
 *
 * ONE MECHANISM, PERSONAS AS DATA READ AT RUN TIME (W1091; library format 4: W1334 §5.5): /usr/share/omci-ng/personas.json
 * (build/personas.json, compiled from the source of src/presets/ by lib_dist.py) + one MIB template per template device
 * (persona/<file>) + the owner's local profiles (/etc/omci-ng/models/x_<name>.json), read by ONE loader at every
 * configuration load (omcid_library.h: the schema, the local profiles' rules, the fallbacks). Adding a persona is a JSON
 * entry (and a template for a template device); only an answer rule no persona had before needs code: one quirk bit
 * implemented at its site here or in the handler.
 *
 * THE RULE (W1079, the user 2026-11-03, final): "if the OLT asks for a ME, we should always assume the OEM ONT has it and we
 * should fake, unless of course we have data (logs, firmware) that tell us the OEM ONT does not have it and replies in some
 * other way." So THE DEFAULT POLICY below answers every identity, and overrides need EVIDENCE — each fact carries its own:
 * `model` (a recording or the firmware of that model), `maker` (every decoded image of the maker agrees: the orchestrator's
 * maker consensus, W1091 brief) or `provisional` (one image, a tester patch: loaded and shown; a family's or an automatic
 * model's is HELD — the resolver's word, never the library's: omcid_profile.h R6 (A) — until the owner's word applies it:
 * gpon.onu.persona_fact, or the model chosen by name). TWO KINDS of LAYER DOCUMENT, walked per fact (the owner's rows first,
 * then the model's, then the family's — omcid_profile.h R5):
 *   a DEVICE           a stock ONT MODEL, chosen by the CONFIGURED identity (one of its `ids`: gpon.onu.vendor_id equal,
 *                      gpon.onu.equipment_id starting with the prefix, both decoded and trimmed as config_onu reads them,
 *                      omng_ident.h — an AUTOMATIC device: a match list and evidence model | maker, omcid_persona_automatic),
 *                      or only by the owner's gpon.onu.persona (no match list: `ma5671a_own`, STRICT — W1081: Huawei's
 *                      MA5671A firmware; provisional evidence: the label devices, a local profile; TASKS #707, the user
 *                      2026-11-05: the stick's own serial no longer selects it — an
 *                      HWTC serial is a Huawei ONT, the huawei family, unless an ISP is shown to issue the MA5671A itself).
 *                      A TEMPLATE device (mib: the FGW6, the G-010G-R — TASKS #748) brings the OEM's MIB template and its
 *                      shape (a template the owner names — gpon.onu.mib_file — replaces the SHAPE only: the device stays
 *                      in force, its sinks and router point do not apply; omcid_profile.h R4); a profile whose resolved
 *                      `accept` is strict / promiscuous replaces the default policy, one with `accept` default (the
 *                      G-010G-R, the F601) refines it with its facts.
 *   a FAMILY           an OMCI software family — a run-time LAYER under the model (W1334 §5.5), never the owner's choice:
 *                      the one the model names (`family`), else the one of the 4-letter maker code of the serial in use (the
 *                      user's rule: the stock ONT is the one the serial names — the stick's own HWTC serial included, TASKS
 *                      #707; omcid_profile.h R2): it refines the default policy with its statements of evidence `maker`
 *                      (Huawei: 28 images agree), presents its cell 257.2 where the model does not (Huawei: 0x85, W1086) and shows
 *                      the rest (omcid.json persona.family; its `answers` is a shown description, never the answer rule).
 * THE ANSWER FACTS (omcid_accept.c applies them): `known_classes` (the OEM's class set: outside it omcid's own answer stands —
 * 4 for a class omcid lacks too — nothing is faked or stored), `success_classes` (answered done though outside it: FiberHome's
 * five), `refusals` (class + actions keep omcid's answer, or get the OEM's own `result`: Huawei's 2 for a message type the
 * class has no handler for), `classes` (the OEM's layout of a class omcid does not model and its `defaults`: what a FAKED Get
 * answers — never "success, mask 0", which a Huawei OLT re-sends and resets on, W942). An OLT's maker never chooses anything:
 * the refusal rows W1079 keyed on the OLT-G vendor are the stock ONT's now (ME 441: the G-010G-R's firmware has none, and no
 * Huawei family has it; ME 247's Test: the ZTE F601's). The serial is a credential: only its 4-letter vendor code is kept
 * (omcid_config.c).
 *
 * WHAT A PERSONA SETS (each where omcid already decides it):
 *   mib        the MIB template (the loader reads its file into memory; the -p word is "persona:<name>", omcid_main.c tmpl_load) —
 *              the shape while the owner's uni_type is its router point's port type, his pon_slot / ip_hosts transforms over
 *              it (omcid_profile.h R4; W1334 §5.6, part O4a);
 *   cells      the identity the OLT reads (W1334 §5.5, format 4: struct omcid_cell — ME 256 / 257 / 7, one coordinate each, a
 *              PROFILE_FIELDS row each): THE CELL LOOP (omcid_config.c) presents the first layer's in force — the owner's, the
 *              model's, the family's (257.2 alone), the module's. omcid itself runs -o's OMCC version (160): it selects internal
 *              tables the OEM's software does not share (the ME 84 operations, omcid_me_equip.c); the module runs the MIB
 *              text's traffic management option whatever cell 256.4 presents (OMCID-FIX(tm mode own), W1164);
 *   router     the class of the module's own point P0 (omcid_place.c) when the MIB holds both a PPTP and a VEIP — the
 *              router point when the OLT's plan names none of the module's points, and its tie-break (TASKS #696);
 *   dying_gasp (TASKS #688, W1092) a reboot of ours (omng_reboot.c, reading persona.json's row dying_gasp) is announced to
 *              the OLT with a PLOAM Dying_Gasp first, as the OEM's stack announces a clean stop (omng_line.h: the message,
 *              the O5 gate, the evidence). Absent = true; false for `ma5671a_own` (7.5.1 sends none). No persona: true. The
 *              owner's gpon.onu.persona_dying_gasp wins over the model's (W1189). A
 *              re-registration (omcid's reload, the start after a restart or a crash) never sends one, whatever this says
 *              (W1107, omng_line.h: the data). OMCID-FIX(dying gasp);
 *   unsupported (W1334 §5.5: a model's or the owner's, never a family's — a family's `answers` is shown) OMCID_UNSUP_SUCCESS:
 *              omcid_persona_answer (the dispatcher) answers a failing Create / Delete / Set / Get / Set table with success,
 *              every other content byte 0, a write counted in the MIB data sync — and notes it; nothing answers from what it
 *              wrote (the FGW6's stack does not store a class outside its table), but a write on what the module lacks is the
 *              ENGINE's record (W1430 (f), part C7: omcid_accept_record — the placement and the owner read it, no answer does);
 *              OMCID_UNSUP_REFUSE = omcid's own answers (stock2's: a request
 *              the module cannot carry out is refused with the class's own code, nothing stored); OMCID_UNSUP_DEFAULT (W1091: a
 *              model with no rule of its own) = the default policy below, refined by the persona's answer facts. Refuse /
 *              success replaces the default policy (the profile answers by its own rule);
 *   sink       classes whose handler group is replaced by the model's store-only stand-in (omcid_persona_class);
 *   classes    a TEMPLATE device — and (W1334 §5.3, part M2) a row model for the classes its rows state in force, never an
 *              engine-owned or module-made one: the OEM's classes omcid lacks (and, `replaces`, those it numbers like one of omcid's),
 *              store-only (their Get presents `gets`) or a PM class run by the PM group with module counters bound in data
 *              (omcid_pm.h, W1297); any other persona: layouts and defaults for a faked Get (omcid_persona_layout); any persona,
 *              a class omcid models: the OEM's access of its attributes (Set), the attributes its class lacks (`absent`: a Get
 *              answers the undefined-attribute rule, a Set 9, never uploaded), has at every OMCC version (`present`, TASKS
 *              #748) or only leaves out of its upload (`not_uploaded`, W1297) — omcid_persona_class_fact (TASKS #735 / #736);
 *              a class's entry may hold in one MODE of its persona (`mode`, W1344: what the stock ONT does per OLT maker,
 *              decided on the OLT the module keeps — omcid_olt.h) and for one OLT release (`when`, W1297: the G-010G-R's
 *              65281 / 65291 / 65293 / 65308, read on this session's OLT-G row);
 *              the device's whole class set and layouts may be GENERATED from its OEM's tables (src/presets/gen_oem_classes.py);
 *   capability (W1303) a class omcid implements only for the stock ONTs that have it (me_class.persona_gated: ME 441 ONU3-G) is
 *              registered, and its instance created after the template, while the class set in force names it or the owner's
 *              persona_class row says present (omcid_persona_states); the OEM's layout of it in the library restates it (the
 *              loader checks the layouts agree), its not_uploaded is the OEM's upload;
 *   me_types   ME 287 attribute 1;
 *   policy     (W1334 §5.5) THE TYPED ANSWER POLICY, struct omcid_policy below: four slots, each a word of its own
 *              vocabulary (the first the module's own answer), and the six BEHAVIOURS (OMCID_PQ_*) — a model's or a family's
 *              statement, the first layer in force giving it WHOLE (a slot it leaves unstated is the module's default); each
 *              item of the custom profile's `list policy` then replaces ONE slot or behaviour (omcid_profile.c, W1334 §5.6);
 *   ext_lengths (TASKS #745, W1163, W1164) the content length of an EXTENDED answer (device id 0x0B) as the OEM's stack builds
 *              it, per message type, optionally per result (one or a list): the dispatcher's last step
 *              (omcid_persona_ext_shape) pads it with zero bytes to that length or cuts it there — an answer that carries
 *              attribute values (Get, Get current data, Get next) keeps them: its length is the header's. The TABLE IN FORCE:
 *              the model's when it states one or answers by its own rule, else the family's (as the policy), else G.988's (W1164:
 *              g988_len in omcid_persona.c, OMCID-FIX(ext lengths g988) — G.988 where no OEM evidence exists). In it the first
 *              row naming the action (and the result, when the row names results) gives the length; an answer no row names
 *              keeps its length. Huawei (11 decoded HGU stacks, one table): G.988's lengths, but a Set answered with its result
 *              alone unless its handler refused it with 9 (then 5: result and both masks) — R020 bin/omci
 *              OMCI_PRO_SetOutMsgLength @0x21f70 (table @0x7f904), OMCI_PRO_SetFailOutMsgLength @0x21fa8 — and Start / End
 *              software download 6 / 5 (W1164: R020 libomci_smp.so OMCI_UPD_StartDownloadProc @0xf73c writes the result and
 *              the window, OMCI_UPD_EndDownloadProc @0xfecc the result alone, into the answer OMCI_PRO_ProcMsg zeroed,
 *              memset_s @0x24398). ma5671a_own states stock2's (W1164: stock2's msg_handle answers a refusal it makes
 *              itself — 2 / 4 / 5 / 7 — with the result alone, its handlers G.988's header; stock2 executed under
 *              omcid_exec_diff);
 *   refuse     (W1164) a class fact's VALUE rules: an OLT Set writing attribute n with a value in [min, max] is answered with the
 *              OEM's result, every other content byte 0, and nothing is carried out (omcid_persona_value_refusal, run by
 *              omcid_set_perm once the Set is otherwise valid; OLT frames only). `mode` = only in that mode of the persona
 *              stating the rule (W1344). The default policy keeps the answer (the OEM refuses it). Huawei ONU-G: attribute 4
 *              or 6 above 1 -> 3, attribute 6 = 1 -> 9 in the huawei engine's mode `huawei` — its own maker's OLT kept, or
 *              none yet (R020 OMCI_ME_OntSet @0x56924: fcn_563e0 / fcn_56530 — every V3R016-V5R020 image);
 *   sw_images / test_readings  a template device's ME 7 and its ANI-G self-test's extra readings as its OEM presents them
 *              (TASKS #736).
 *
 * THE DEFAULT POLICY (TASKS #689 "Added", W1066; W1079; omcid_accept.c) — every OLT session no strict / promiscuous device
 * answers, refined by the facts of the model (unsupported default) and of the family in force (W1091, THE ANSWER FACTS above).
 * OMCID-FIX(default accept). OLT frames only (the CLI / API / the Service Map's overlay keep omcid's own answers):
 *   1. a CONFIGURATION request — Create, Delete, Set, Set table — is answered success. The class's handler runs first, as it
 *      always did: what it carries out is carried out. What it refuses is STORED (omcid_accept.c: an unknown class, a Create
 *      the class refused, an instance the module lacks, a value the class refused on an ME it has) — never in the MIB, never
 *      driven, so a refused value cannot reach the GPE — and counted in the MIB data sync as a write carried out. A Delete of
 *      what is not there is answered done (the state the OLT asked for holds).
 *   2. a READ (Get, Get next, Get current data) of an entity the OLT CREATED or SET reads back what is stored (never "Set 0 /
 *      Get 5"); an OLT Get of an ME the module has reads the values it held for it.
 *   3. a PROBE — a Get, Get next, Get current data or Test of a class or instance nobody created or set — answers as an
 *      existing ME would (W1079): a Get / Get current data with the stock ONT's values where its layout is known (the model's
 *      layout, else the persona library's — W1091 — filled with the stock ONT's defaults where the library has them, zeros
 *      elsewhere), else success with no attribute; a Get next as an empty table does; a Test with success (no Test result
 *      follows: an open question). Nothing is stored; the request is recorded. A refusal row keeps omcid's answer (or gives the
 *      OEM's own result), and so does a class outside the stock ONT's class set.
 *   EXCEPTIONS (each keeps omcid's own answer): ME 2 (the MIB itself) · ME 7 (the software images: TASKS #485's capture and
 *   pretence) · ME 256 / 257 (the identity the module presents follows the configured identity) · a Set naming an attribute
 *   the class defines read-only, does not define, or does not support at the session's OMCC version (G.988's 9: not
 *   configuration — the module's own report) · result 7 (instance exists) · result 6 (device busy: the OLT retries) · the
 *   Delete of an ME the module has and could not delete (it still runs) · a refusal row · a RESOURCE REFUSAL (below: the store
 *   itself grows under the memory floor, TASKS #746).
 *   The owner reads every request answered as done or as present and not carried out — probes too: omcid.json `persona`
 *   (accept "default", accepted[]).
 *
 * THE RESOURCE REFUSAL (W1079, user 2026-11-03 Q2; the rule above concerns MEs, not a full table) — a write the module DRIVES
 * and cannot fit, told apart from "hardware the module lacks" by what happened while the request ran, never by its result
 * byte (both answer 1 / 3): a driver request failed (omci_api_issue / _optic / _fd: an ext-VLAN or other GPE table full, the
 * driver refusing), a growable table could not grow (omcid_rows: the memory floor), or the dispatcher could not add the ME to
 * the MIB. Every refusal of "hardware we lack" issues no failing driver request (the handler refuses before it drives: an
 * absent class, instance or associated ME). The dispatcher starts each OLT frame with omcid_resource_begin();
 * omcid_resource_mark() records the cause. A refused write with a cause is answered with the class's own code under a STRICT
 * persona and under the default policy (never stored: the OLT must learn the service failed); only a PROMISCUOUS persona
 * answers 0, as its OEM does. In every mode the owner reads it: omcid.json `persona.refused[]` (class, its name, instance,
 * action, the result, the cause, count, last_s) and one syslog warning per entry naming the item that is not delivered.
 */
#ifndef OMCID_PERSONA_H
#define OMCID_PERSONA_H
#include "omcid.h"
#include "omcid_table.h"
#include "base/base.h"
#include "sysglue/omcid_rb.h"
#include "../common/profile_fields.h"   /* PROFILE_POLICY: the policy vocabulary (its rows ARE the slots and behaviours) */

/*@ W1334 §5.5 `unsupported` — what the MODULE does with what it cannot carry out: REFUSE = omcid's own answers (the module IS
 * that ONT: ma5671a_own, chosen by name); SUCCESS = a failing request answered success (the FGW6's own); DEFAULT = the default
 * policy below, refined by the persona's answer facts (known_classes, refusals, layouts and defaults). A model or the owner
 * states it, never a family */
enum { OMCID_UNSUP_REFUSE = 0, OMCID_UNSUP_SUCCESS = 1, OMCID_UNSUP_DEFAULT = 2 };
/*@ a family's `answers` — SHOWN, never a rule (W1334 §5.5 S1): what the OEM's dispatcher does with what THE OEM ONT lacks */
enum { OMCID_ANS_STRICT = 0, OMCID_ANS_PROMISC = 1 };
/*@ THE POLICY SLOTS (W1334 §5.5) and the words of each, in the vocabulary's order (PROFILE_POLICY, the row's words): word 0 is what
 * a slot holds where no layer states it — the module's own answer, but for create_unknown_class. unknown_class: a request naming
 * a class outside the stock ONT's class set, before any handler or store (omcid_dispatch.c, omcid_persona_unknown) — 4 = answered
 * 4; 0 = answered DONE WITH NOTHING (W1334 C5): result 0, no content (a Get's masks 0), nothing kept, nothing carried out, a write
 * counted in the MIB data sync as every write answered 0 is; under either word the class is no ME of the upload
 * (omcid_persona_class_denied) · create_unknown_class (W1334 C5, the owner's ruling of 2026-11-20): the same for a CREATE alone —
 * word 0 (unknown_class) = as unknown_class answers it, then default · 4 · 0 = unknown_class's words, in order
 * (omcid_policy_unknown_word) · absent_instance: 5 = a request other than a Create naming an instance the
 * module neither holds nor stored, of a closed instance set, answered 5 (omcid_accept.c) · absent_action: 2 = a Create, or a Set
 * of an instance the module holds or stored, of a class whose entry in force carries its table's `actions` word without that
 * action, answered 2 before the class or the store (omcid_dispatch.c; W1334 C2) · get_undefined: a Get naming an
 * attribute the class does not define (omcid_me_base.c omcid_get_result: 1 / 3 / 9 bare — every mask 0 — / 9 with the masks;
 * default = 9 with the attribute in the optional mask, G.988's) · table_with_others: all = a Get of a table attribute with
 * other attributes answers them all, the table's size in place (omcid_table.c) */
enum { OMCID_POL_UNKNOWN_CLASS = PP_UNKNOWN_CLASS, OMCID_POL_CREATE_UNKNOWN_CLASS = PP_CREATE_UNKNOWN_CLASS,
       OMCID_POL_ABSENT_INSTANCE = PP_ABSENT_INSTANCE, OMCID_POL_ABSENT_ACTION = PP_ABSENT_ACTION,
       OMCID_POL_GET_UNDEFINED = PP_GET_UNDEFINED, OMCID_POL_TABLE_WITH_OTHERS = PP_TABLE_WITH_OTHERS, OMCID_POL__N = PP_SLOT_N };
enum { OMCID_UC_DEFAULT = 0, OMCID_UC_4 = 1, OMCID_UC_0 = 2 };
enum { OMCID_CU_AS_UNKNOWN = 0, OMCID_CU_DEFAULT = 1, OMCID_CU_4 = 2, OMCID_CU_0 = 3 };   /* (CU_x = UC_x + 1) */
enum { OMCID_AI_DEFAULT = 0, OMCID_AI_5 = 1 };
enum { OMCID_AA_DEFAULT = 0, OMCID_AA_2 = 1 };
enum { OMCID_GU_DEFAULT = 0, OMCID_GU_1, OMCID_GU_3, OMCID_GU_9_BARE, OMCID_GU_9_MASKS };
enum { OMCID_TW_STOCK = 0, OMCID_TW_ALL = 1 };
/* a layer's policy: each slot's word (its index in the slot's vocabulary) and the behaviours on (OMCID_PQ_*) */
struct omcid_policy {
	u8  slot[OMCID_POL__N];
	u32 behaviours;
};
/*@ W1334 C5: the word (OMCID_UC_*) that answers ACTION on a class outside the stock ONT's class set — for a Create the word
 * create_unknown_class states, else (it states none: word 0) unknown_class's; for every other action unknown_class's */
u8 omcid_policy_unknown_word(const struct omcid_policy *pol, u8 action);
/*@ W1334 §5.5 (C), C5: an own rule (`unsupported` refuse | success) reads a class set only where the policy answers a class outside
 * it by a word of its own — unknown_class 4 or 0, or a Create's word other than the module's own */
bool omcid_policy_reads_set(const struct omcid_policy *pol);
/* what a layer document is: a stock ONT MODEL (a device: chosen by the identity, or by name) or a FAMILY (an OMCI
 * software family: the model's own, else the one the serial's maker code names) */ /*@ W1334 §5.5 */
enum { OMCID_PK_MODEL = 0, OMCID_PK_FAMILY = 1 };
/* the evidence of a fact (omcid_library.h): a recording / the firmware of that model; every decoded image of the maker; one
 * image or a tester patch (a family's or an automatic model's: held, not applied — omcid_library.h EVIDENCE) */
enum { OMCID_PEV_MODEL = 0, OMCID_PEV_MAKER = 1, OMCID_PEV_PROVISIONAL = 2 };
/* what a device's evidence comes from (struct omcid_persona.evidence_from; the words: omcid_library_evfrom_word) —
 * its own firmware read, or a recording of it answering an OLT */ /*@ W1208 */
enum { OMCID_PEF_FIRMWARE = 1u << 0, OMCID_PEF_RECORDING = 1u << 1 };
/*@ W1189: the kinds of fact a persona carries, in the order the status document lists them (persona.facts[].kind:
 * omcid_persona_fact_name). W1334 §5.3 EVIDENCE (part M1b): INSTANCES — a model's own instances as rows, each row under its own
 * evidence (struct omcid_inst_row), its unit the class; never a family's. W1334 §5.5 "The fact kinds" (part O3): the kinds' ONE
 * home is ../common/profile_fields.h PROFILE_FACTS — one row per kind in THIS order, THE ROW INDEX IS THE KIND (its word, and
 * whether a switch names it): asserted below, and omcid_test_profile.c t_persona_fact_kinds ties each kind to its row */
enum { OMCID_PF_POLICY = 0, OMCID_PF_KNOWN, OMCID_PF_ABSENT, OMCID_PF_SUCCESS, OMCID_PF_REFUSALS, OMCID_PF_FIXED,
       OMCID_PF_CLASSES, OMCID_PF_EXT_LEN, OMCID_PF_SINK, OMCID_PF_ROUTER, OMCID_PF_SWIMG, OMCID_PF_READINGS,
       OMCID_PF_ME_TYPES, OMCID_PF_INSTANCES, OMCID_PF__N };
_Static_assert(PROFILE_FACTS_N == OMCID_PF__N, "PROFILE_FACTS: one row per OMCID_PF_* kind, in the enum's order");

/*@ THE BEHAVIOURS (W1334 §5.5): one bit per OEM behaviour that is no answer rule, implemented once at its site — bit i is the
 * vocabulary's behaviour row PP_BEH0 + i (../common/profile_fields.h PROFILE_POLICY):
 *   EVTOCD_TPID_8100    omcid_me_vlan.c evcd_create: a new ME 171 holds input / output TPID 0x8100 (what the OLT reads back;
 *                       the hardware gets 0x8100 for an unset TPID with or without it: omcid_api_vlan.c ev_tpid)
 *   CP_VENDOR_FROM_MIB  omcid_me_equip.c circuit_pack_init: the template's vendor id stays
 *   CP_TYPE_ANY         omcid_me_equip.c omcid_default_validate: a cardholder / circuit pack of any plug-in type
 *   DYN_PWR_LATER       omcid_me_equip.c (TASKS #736): ME 336 in G.988's 12-attribute layout at any OMCC version, its capability
 *                       bounded to 0x7 (not 0x3), the OLT's mode stored and reported but never handed to the driver (it gets
 *                       mode 0: the module never sleeps)
 *   ANIG_TEST_ANY       omcid_me_equip.c equip_test (TASKS #735): an ANI-G Test of any select byte runs the self test (stock2:
 *                       select 7 only, else 3)
 *   ACTIVATE_KEEPS_COMMIT omcid_me_swimage.c swim_activate (W1462 SW): an OLT's Activate moves the running image and leaves the
 *                       committed one where it was, as CIG's MecMgr does (W868 §6); without it the Activate also commits, as
 *                       stock2 (0x4417a6) */
#define OMCID_PQ_EVTOCD_TPID_8100   (1u << (PP_EXT_VLAN_TPID_8100 - PP_BEH0))
#define OMCID_PQ_CP_VENDOR_FROM_MIB (1u << (PP_CP_VENDOR_FROM_MIB - PP_BEH0))
#define OMCID_PQ_CP_TYPE_ANY        (1u << (PP_CP_TYPE_ANY - PP_BEH0))
#define OMCID_PQ_DYN_PWR_LATER      (1u << (PP_DYN_PWR_LATER - PP_BEH0))
#define OMCID_PQ_ANIG_TEST_ANY      (1u << (PP_ANI_G_TEST_ANY_SELECT - PP_BEH0))
#define OMCID_PQ_ACTIVATE_KEEPS_COMMIT (1u << (PP_ACTIVATE_KEEPS_COMMIT - PP_BEH0))


/* a value a persona class's Get PRESENTS in place of the stored bytes */
struct omcid_persona_get {
	u16 cls;
	u8  attr, len;
	u8  v[4];
};

/* a template device's ME 7 instance as the OEM presents it (omcid_me_swimage.c: the boot picture the pretence lays
 * over; an owner's configured software version still wins for attribute 1) */ /*@ TASKS #736 */
struct omcid_persona_swimg {
	u8 version[14];
	u8 committed, active, valid;
};
/* ME 7 attributes 5 / 6 of image i as the model's cells state them (7.i.5 the product code, 7.i.6 the
 * image hash: `sw_images` entries' product_code / image_hash) — the instance's STORED values where the class in force has the
 * attribute (a derived ME 7: omcid_me_swimage.c), never the pretence's */ /*@ W1342 (W1334 step 2) */
struct omcid_persona_swcell {
	u8 product_code[25], image_hash[16];
	bool has_pc, has_hash;
};
/* a reading the OEM appends to the ANI-G self-test result (omcid_me_equip.c omcid_equip_test_result) */ /*@ TASKS #736 */
struct omcid_persona_reading {
	u8  type;
	u16 value;
};
/* one identity a persona matches: vendor id + equipment-id prefix */
struct omcid_persona_id {
	const char *vendor, *equip;
};

/*@ a documented refusal of the stock ONT (TASKS #664, ISPC12 Z12-05, W1085 §5 — re-keyed onto the stock ONT by W1091: the
 * model or the family in force carries it, never the OLT's maker): these requests of this class keep omcid's answer, or get
 * the OEM's own result */
struct omcid_refusal_row {
	u16 cls;
	u32 actions;                           /* 1 << OMCI_ACT_* */
	s16 result;                            /* the OEM's result code; -1 = omcid's own answer */
	u8  evidence;                          /* OMCID_PEV_* */
};

/* one row of a persona's extended answer lengths — the first row naming the request's action (and the answer's
 * result, when the row states one) gives the answer's content length */ /*@ TASKS #745 */
struct omcid_ext_len {
	u32 actions;                           /* 1 << OMCI_ACT_* */
	u16 results;                           /* 1 << the answer's result byte (0-9); 0 = any */
	u8  len;                               /* the content length (the header's, for an answer carrying values) */
};

/* one VALUE rule of a class fact (`refuse`): an OLT Set of attribute n with a value in [min, max] gets the OEM's result */ /*@ W1164 */
struct omcid_val_refusal {
	u8   n;                                /* the attribute (1-16; at most 4 bytes in the class's layout) */
	u8   result;                           /* the OEM's result (1-7, 9) */
	u8   mode;                             /* only in this MODE of the persona stating the rule (1 + its index in that
						* persona's `modes`, omcid_olt.h); 0 = in every mode */ /*@ W1344 */
	u32  min, max;                         /* the values refused, inclusive */
};

/*@ W1297 / W1299, W1344 (W1334 step 4): the OLT RELEASE a class entry applies to (`when`: a version range, the one atom a class
 * entry may state — what the OEM switches by the OLT's maker is a MODE, omcid_olt.h) — read from this session's OLT-G row of
 * the live MIB (omcid_olt_row: libmib's MIB_AluIsTableOnCurVersion reads its OLT-G row) */
struct omcid_olt_cond {
	u8   vlen;                             /* olt_version: the bytes compared */
	u8   voff;                             /*@ olt_version_at: the first byte compared (W1303: Nokia's parser reads bytes 4-5) */
	u8   vmin[4], vmax[4];                 /* inclusive, on the version's bytes from voff */
};

/* ONE NAMED MODE of a persona — what the stock ONT does per OLT maker, entered on the OLT it
 * KEPT (omcid_olt.h: the first mode whose `when` holds on the kept record, the last unconditional) */ /*@ W1344 (W1334 step 4, W1333 R2) */
struct omcid_mode {
	const char *name;                      /* a-z, 0-9, _; at most 16 */
	u8   ident;                            /*@ olt_identified: 0 = no atom, 1 = the kept record holds an identification (W1334
						* §5.4.1: by OLT-G or by a rule — its vendor may be "", an OLT that names none), 2 = it
						* holds none */
	u8   vendor_op;                        /* 0 = no vendor atom, 1 = olt_vendor (equal), 2 = olt_vendor_not (an identification
						* that names no vendor is not that vendor) */
	u8   vendor[4];
	struct omcid_olt_cond ver;             /* ver.vlen 0 = no version atom */
};

/* ONE RULE of a layer document's `identify` list — an OLT request other than OLT-G that
 * identifies the OLT as the stock ONT does (the Huawei HGUs: a Set of ME 350 -> a Huawei OLT, a Set of ME 262 -> a third
 * party's). The list is read by THE WALK (omcid_olt.h: the first layer of the profile that states modes gives it), the first
 * rule the OLT's request matches identifies; the OLT-G rule is every model's own (omcid_olt.h) and no list states it */ /*@ W1334 §5.4.1 (L5 (a), part I1) */
#define OMCID_IDENT_MAX 8u
struct omcid_ident_rule {
	u16  cls;                              /* the class the request names */
	u8   action;                           /* OMCI_ACT_SET or OMCI_ACT_CREATE */
	bool open_only;                        /* `while: unidentified`: only while no identification has been made since the
						* OLT's last MIB reset */
	u8   vendor[4];                        /* `as.vendor`: the vendor the identification names; all zero = "" (the OLT names
						* none) */
};

/* a class the library lays out: a TEMPLATE device's store-only class (registered in its MIB), or a layout + the OEM's default
 * values for a FAKED Get (the default policy's probe answer) */
struct omcid_lib_class {
	struct me_class cls;                   /* cls.attrs NULL = a class omcid models: defaults on the model's layout */
	struct omci_tbl_class tbl;
	const u8 *def;                         /* the default image (OMCID_ME_DATA_MAX bytes, def_on's offsets); NULL = none */
	const struct me_class *def_on;         /* THE ENTRY KEEPS ITS LAYOUT: the layout the loader laid the entry
						* — and def — on (omcid_library.c one_class: the entry's own class — a class of its
						* own, a derived one —, else omcid's — the model's stand-in, else the registered
						* class — OF THE LAYOUT the compiled `layout` names, part M4f); set for every entry
						* that has a layout, read by every reader of def (the image, the probe, the store,
						* the export) and by the registration (omcid_fallback.c omcid_layout_stated: which of
						* omcid's layouts of the class the entry is laid on — the compiled `layout`'s one
						* place) — none chooses it again. A copy of the entry points at the original's layout */ /*@ W1334 part M4e */
	u16 def_mask;                          /* the attributes that have a default */
	/* what the OLT is SHOWN of an attribute, the OEM's word over omcid's model — read by ONE
	 * accessor (omcid_mib.c omcid_attr_shown); each from an access word (R / RW / RWS / RS / W / - / WS: the class entry's `access`,
	 * a restatement's attrs' — omcid_library.c) */ /*@ W1342 (W1334 step 2, TASKS #782) */
	u16 wr_on, wr_off;                     /* attributes the OEM makes writable / read-only */ /*@ TASKS #735 */
	u16 rd_on, rd_off;                     /*@ attributes the OEM lets the OLT read where omcid's model does not (W1334 §5.2.1
						* F4) / does not let it read (W / -) */
	u16 sbc_on, sbc_off;                   /* attributes the OEM sets / does not set by create */
	u16 added;                             /* a DERIVED class — attributes the OEM's class has and omcid's lacks,
						* appended to omcid's class (cls: its handlers, its attributes at their offsets),
						* stored and presented, never driven (omcid_mib.c omcid_me_drive_mask, me_update);
						* 0 = none */ /*@ W1342 */
	u16 absent;                            /* a modelled class's attributes the OEM's class LACKS — a Get
						* answers the stock ONT's undefined-attribute rule, a Set 9, never uploaded (the
						* validity rule, omcid_mib.c attr_valid_in) — and the ones it holds
						* unsupported, below */ /*@ TASKS #736, W1297; W1334 part M31 */
	u16 unsupported;                       /* of `absent`, the attributes the stock ONT's record
						* HOLDS under a support word outside its stack's defined ones — absent FOR THE OLT
						* (a Get, a Set, the upload), HELD for the module: their storage, their default, their
						* place in a Create's content where their word or omcid's says set by create
						* (omcid_mib.c omcid_attr_shown, the one accessor). Always a subset of absent: an
						* attribute in absent and not here is one the record LACKS (no Create carries it, no
						* default — part C1b). The entry's `unsupported` [n…], in every entry form */ /*@ W1334 part M31 (W1434 §1.1-1.3) */
	u16 present;                           /* a modelled class's attributes the OEM's class HAS at every
						* OMCC version (valid, uploaded) where stock2's record gates them by version */ /*@ TASKS #748, W1297 */
	u16 not_uploaded;                      /* attributes that exist (valid for a Get / Set) and are only left out of the
						* MIB upload (the DPN-FX3060V's option-word filter) */ /*@ W1297 */
	/*@ (W1297: a `classes` entry whose attrs RESTATE a class omcid has loads as present = that set, absent = the rest of
	 * omcid's class, each attribute's access word into the masks above — the class stays omcid's; W1342: one that also names
	 * attributes omcid's class lacks loads as a DERIVED class, `added`) */
	bool restated;                         /* THE ENTRY'S FORM — a restatement (its `attrs` restate omcid's
						* class, a derived class among them: omcid_library.c one_class sets it), not a bare
						* entry nor none. A member, never derived from the masks: a restatement may state its
						* items with no access word (an `attrs` item without `access`: no mask then says the
						* form) and it stays a restatement — the export writes it as one (omcid_profile.c
						* x_class), an owner's row lays on it as on one (omcid_prof_attr_lay), every copy
						* carries it */ /*@ W1334 part O6h */
	bool lib;                              /* the entry is the library's OEM table's (omcid_library.h `oem_tables`): an
						* export names the table instead of carrying it */ /*@ W1299 */
	bool unknown;                          /*@ W1299 F8: `known` false — the stock ONT has no such class in the mode / release
						* the entry names (its software answers it as an unknown class: omcid_persona_known) */
	bool act_word;                         /*@ W1334 C2: the entry carries its table's `actions` word (every entry a table
						* document generates whose word its front end read — W1334 C4: a null one, not read,
						* has none; a hand entry, a recording model's: none) — no word, never judged */
	u32 actions;                           /* ... the word: bit a-1 = OMCI action a the stock ONT's class takes (the policy
						* slot absent_action: a Create / Set it lacks answered 2 — omcid_dispatch.c) */
	bool pm;                              /* a PM history class of its own (the PM group's handlers, omcid_pm.h) */ /*@ W1297 */
	u8  src[16];                           /* attribute n's module counter (src[n - 1]: OMCID_PMSRC_*, 0 = none) */ /*@ W1297 */
	const struct omcid_olt_cond *when;     /* the OLT release this entry applies to (NULL = every release; a class's
						* entries are tried in library order, the first that holds is in force) */ /*@ W1297 */
	u8  mode;                              /* the MODE this entry applies in (1 + the index in its persona's `modes`);
						* 0 = every mode */ /*@ W1344 */
	const struct omcid_val_refusal *refuse;   /* the values the OEM's Set refuses (nrefuse 0 = none) */ /*@ W1164 */
	u8  nrefuse;
	u8  evidence;
	/* THE SERVICE AN INSTANCE OF THE CLASS NAMES — the entry's `service` {tp_attr, vid_attr, pcp_attr}: the
	 * attribute (2 bytes) holding a GEM interworking TP's id, the one (2 bytes, low 12 bits) holding the service's VLAN, and
	 * optionally the one holding its priority (0 = none). The placement (omcid_place.c place_class_svc) joins such a TP the OLT
	 * put on no bridge port to the router's bridge; svc_tp 0 = the entry states no service */ /*@ W1447 part FH (TASKS #866) */
	u8  svc_tp, svc_vid, svc_pcp;
};

/*@ ---- W1189 (TASKS #734, the identity redesign; library format 4 since W1334 §5.5 — omcid_library.h, W1189 §1.2) ---- */
/* the five identity texts an owner's option sets (vendor id, equipment id, ONT version, the two software versions — the
 * cells 256.1 / 257.1 / 256.2 / 7.0.1 / 7.1.1), each in its option's own grammar (omng_ident.h; 4 / 20 / 14 / 14 / 14 bytes) */
enum { OMCID_PL_VENDOR = 0, OMCID_PL_EQUIP, OMCID_PL_VERSION, OMCID_PL_SW0, OMCID_PL_SW1, OMCID_PL__N };
/* one piece of ADVICE FOR THE ROUTER (a DEVICE's `router_advice`, at most 8): what the router must do outside OMCI. Shown,
 * never applied by the module, never a value that identifies a unit (no MAC, no address) */
enum { OMCID_RA_WAN_VLAN = 0, OMCID_RA_WAN_PROTO, OMCID_RA_DHCP_VENDOR_CLASS, OMCID_RA_DHCP_CLIENT_ID, OMCID_RA_WAN_MAC_GATEWAY,
       OMCID_RA_IGMP_VERSION, OMCID_RA_MTU, OMCID_RA__N };
struct omcid_router_advice {
	u8   kind;                             /* OMCID_RA_* */
	u8   evidence;                         /* OMCID_PEV_* */
	u8   lines;                            /* the lines it was seen on */
	bool required;
	bool tagged;                           /* wan_vlan */
	u16  num;                              /* wan_vlan: the VLAN id 1-4094 · igmp_version: 2 | 3 · mtu: bytes */
	const char *text;                      /* wan_proto: dhcp | pppoe | static · dhcp_vendor_class: the text (<= 32) ·
						* dhcp_client_id: mac | text; NULL for the other kinds */
};
/* a request the stock ONT answers with a FIXED result before any other path, nothing carried out (`fixed_answers`, at most 32:
 * the library form of an owner's gpon.onu.persona_answer row) */
struct omcid_fixed_answer {
	u16  cls, inst;
	u16  mask;                             /* the request's attribute mask must equal it; 0 = any mask */ /*@ W1208 */
	u8   action;                           /* OMCI_ACT_* */
	u8   result;                           /* 0-7, 9 */
	bool any_inst;                         /* no instance named: every instance */
	u8   evidence;                         /* OMCID_PEV_* */
};

/*@ W1334 §5.5 A CELL — what ONE layer document states of ONE coordinate the OLT reads (PROFILE_FIELDS' `cell` column: the
 * table of the coordinates; the library's `cells`, src/presets/ident_cells.py): its state, and
 *   bytes   a VALUE's exact bytes: a text / version / product code / hash its attribute's width, a text NUL-padded (len =
 *           the width); a number big-endian (len 1, or 2 for a value above 255: 257.3)
 *   words   per unit: what a unit holds; not known: what would settle it; a value: what it is inferred from (`inferred`),
 *           NULL = none
 *   ev      its evidence (OMCID_PEV_*: a model's cell its entry's, a family's its own)
 * A software version that is no ME 7 picture's (7.I.1 without all six flags of both images) is the text the option
 * gpon.onu.omcid_version takes; the identity texts (256.1, 257.1, 256.2) the texts their options take — omng_ident_render of
 * the bytes is that text (omcid_config.c reads it so, as an owner's option) */
/*@ W1334 §5.3 3b (part M1b): A MODEL'S OWN INSTANCES — its compiled rows (omcid_library.h THE COMPILED ROWS, the form member by
 * member), read from mib_rows/<model id>.json for the persona in force alone (omcid_library_attach) and HELD there with the
 * attached copy. Part M2 BUILDS the MIB from them (the texts in force: omcid_mibfile.c) and reads the rows for the closure, the
 * stated classes and the build's filter (omcid_persona.c THE MODEL'S OWN INSTANCES); part M3a makes the companions of its parent
 * rows (omcid_persona.c THE COMPANIONS A ROW MAKES); the class's initial image reads `named` at M4, `unit` at M10 */
struct omcid_inst_val {                    /* a parent row's value: the attribute's exact bytes */
	u8  attr, len;
	const u8 *bytes;
};
struct omcid_inst_parent {                 /* a parent class of a `parent` row, and the parent ids that get no companion */
	u16 cls, nexcept;
	const u16 *except;
};
struct omcid_inst_byid {                   /* `named_by_id`: what that id's values_by_id names (an attribute mask) */
	u16 id, named;
};
struct omcid_inst_idval {                  /*@ W1440 S3 `id_values`: a list row's values at one id (a class in its ids alone) — */
	u16 id, nvals;                     /* the bytes of the SHOWN-ONLY instance at an id the module does not hold */
	const struct omcid_inst_val *vals;
};
struct omcid_inst_row {
	u16  cls;
	u8   evidence;                         /* the row's own: OMCID_PEV_MODEL | OMCID_PEV_PROVISIONAL */
	u8   modes;                            /* the modes it holds in: bit k = the model's mode k (its `modes`); 0 = every mode */
	u8   nu_modes;                         /* not_uploaded_in (bit k); 0 = every mode it holds in */
	bool parent;                           /* a `parent` row (parents[]); else a list row (ids[]: the set the stock ONT holds) */
	bool not_uploaded;                     /*@ a parent row: its companions exist and answer, and are never uploaded; a list row of
						* a class in its ids alone (W1435 §3.2, part M32 (3)): the module's instance at
						* each of its ids likewise (omcid_persona_row_hides) */
	u16  named;                            /* `named`: what its values and per_unit name — attribute n = omci_attr_bit(n) */
	u16  unit;                             /*@ `unit` (W1334 part M10, W1420 L1d): of `named`, its per_unit attributes — no value
						* is stated there: a row's instance takes the class's default (moment (b)) */
	u16  nids, nparents, nbyid, nvals;
	const u16 *ids;                        /* a list row's ids, in the document's order */
	const struct omcid_inst_parent *parents;
	const struct omcid_inst_byid *byid;    /* a list row: the ids whose values_by_id name attributes */
	const struct omcid_inst_val *vals;     /* a parent row's `values`, attribute order */
	const struct omcid_inst_idval *idv;    /*@ W1440 S3: a list row of a class in its ids alone (or 262 / 277 / 278), its values
						* per id — each id's FULL set, attribute order (W1441 CR: the document's id_common
						* with that id's id_values, expanded at the load, the common bytes shared); the ids
						* order where the row states id_common, else id_values' document order */
	const struct omcid_inst_val *icv;      /*@ W1441 CR: its `id_common` alone (in every idv[] entry too), attribute order */
	const struct omcid_inst_idval *gdv;    /*@ W1443 SV: its Get values per id (id_get_common / id_get_values, read as idv[] is):
						* what the OEM answers a Get where it is not what it uploads (omcid_present.c) */
	const struct omcid_inst_val *gcv;      /* (id_get_common alone) */
	u16  nidv, nicv, ngdv, ngcv;
	u16  gown;                             /*@ W1443 SV `get_own`: the attributes a Get answers from the module's own instance */
	const u16 *dalloc;                     /*@ W1443 EA2 `default_alloc_ids` (262): ids whose Alloc-ID is the default allocation's */
	u16  ndalloc;
	u16  unalloc;                          /*@ W1444 UM `unassigned_alloc_id` (262): the firmware's marker of an unassigned T-CONT */
	bool has_unalloc;
};
/*@ W1440 §2.8-2.9 (part S2): THE UPLOAD PLAN — the OEM's MIB upload record list a model states per mode (its rows document's
 * `upload`, omcid_library.h THE COMPILED ROWS). A plan in force makes the MIB-upload snapshot walk the plan (omcid_mib.c
 * mib_copy_plan): each record whose instance the MIB uploads is packed as the record says (its mask; a PLAIN record the
 * instance's own bytes, a VALUES record the stated bytes at those attributes), a RAW record is its bytes whatever the MIB holds,
 * a record whose instance the MIB does not upload is skipped; then every uploaded instance no record names, by today's rule */
enum { OMCID_UPR_PLAIN = 0, OMCID_UPR_VALUES = 1, OMCID_UPR_RAW = 2 };
#define OMCID_UPLOAD_RECS_MAX 1024u            /* records of one plan (lib_dist.py UPLOAD_RECS_MAX; the household's: 126) */
#define OMCID_UPLOAD_PLANS_MAX 8u              /* plans of one model: at most one a mode */
struct omcid_upload_rec {
	u16 cls, inst, mask;
	u8  kind;                              /* OMCID_UPR_* */
	u8  len;                               /* the body's bytes: RAW at most 26; VALUES (attribute, length, bytes)… */
	const u8 *body;
};
struct omcid_upload_plan {
	u8  modes;                             /* bit k = the model's mode k; 0 = every mode */
	u8  evidence;                          /* OMCID_PEV_MODEL | OMCID_PEV_PROVISIONAL: in force as a row of that evidence is */
	u16 unknown;                           /*@ its records whose value is not held (the compile's count: W1440 D7) */
	u16 nrecs;
	const struct omcid_upload_rec *recs;   /* the OEM's order */
};
/* the MIB-upload snapshot of m under plan pl (omcid_mib.c; mib_copy_ex calls it with the plan in force): 0, or <0 = aborted */
int mib_copy_plan(struct omci_ctx *ctx, struct mib *m, const struct omcid_upload_plan *pl);
struct omcid_inst {
	const char *text[2];                   /* the generated lines by evidence class — [0] model, [1] provisional — in the template
						* loader's own grammar (omcid_mibfile.c); NULL = none */
	u32  text_len[2];
	const struct omcid_inst_row *rows;
	u32  nrows;
	const u16 *not_created, *not_decoded;  /* classes, in the document's order */
	u32  nnot_created, nnot_decoded;
	const u16 *ids_alone;                  /* the classes DECODED IN THEIR IDS ALONE (ascending; the model gives
						* their ids, the module their bytes — omcid_persona_module_gives) */ /*@ W1334 part M9 */
	u32  nids_alone;
	u32  value_unknown;                    /*@ W1440 S3J: `value_unknown` — the bytes of its shown instances no row value or class
						* default gives, counted at the compile (lib_dist.py shown_value_unknown); 0 = none */
	const char *words;                     /* `values_not_decoded`: the model's words (NULL = it states none) */
	bool beside_text;                      /* `beside_text`: the rows stand BESIDE the model's MIB text — they are
						* NOT its whole statement of instances (omcid_persona_rows_whole); false = they are */ /*@ W1431 §1.2 */
	const struct omcid_upload_plan *plans; /* the upload plans, at most one a mode (none: the upload is today's walk) */ /*@ W1440 part S2 */
	u32  nplans;
	u32  bytes;                            /* the memory the parsed rows hold (the attachment's arena): the tests' view */
	u8   sha[32];                          /* the document's SHA-256 (persona.base.key covers the rows a model states) */
};

enum { OMCID_CELL_VALUE = 0, OMCID_CELL_PER_UNIT, OMCID_CELL_NOT_KNOWN };
struct omcid_cell {
	u16 cls, inst;
	u8  attr, state, len, ev;
	const u8 *bytes;
	const char *words;
};

/*@ W1446 FL (TASKS #871): A MODEL'S FIDELITY — the library entry's `fidelity` (src/presets/lib_dist.py fidelity_of: compiled from
 * tools/corpus/fidelity.json, never stated by hand): the evidence grade g (3 measured on the real ONT and matched on a line · 2 a
 * recording of its upload, or a firmware decode stating every decision value · 1 partly known), the line l, the strongest source
 * s, the decision values known k / inferred i / not known u, the upload bytes z that go out as zero, the decision values ua that
 * are not known or inferred, and at most three asks (ids of the library's table, struct omcid_fid_ask) */
#define OMCID_FID_UA_MAX   40u
#define OMCID_FID_ASKS_MAX 3u
#define OMCID_FID_CMDS_MAX 8u
#define OMCID_FID_ID_MAX   32u
#define OMCID_FID_CMD_MAX  200u
enum { OMCID_FID_L_NONE = 0, OMCID_FID_L_RUNS, OMCID_FID_L_MATCHED };
struct omcid_fid {
	u8  g, l, s;                           /* grade 1-3 · OMCID_FID_L_* · omcid_fid_word(1, s) */
	u8  nua, nasks;
	u16 k, i, u, z;
	u16 p;                                 /* the fourth count, "the unit's own or live" (part FT3; has_p false = not stated) */
	bool has_p;
	const char *const *ua;                 /* nua decision values: CLASS.ATTR, or CLASS.WORD (262.in_use) */
	const char *asks[OMCID_FID_ASKS_MAX];  /* ask ids (each one of the library's table) */
};
struct omcid_fid_ask {                     /* the library's `fidelity_asks`: one ask, compiled once */
	const char *id, *where, *family, *doc;
	const char *cmds[OMCID_FID_CMDS_MAX];
	u8 ncmds;
	bool priv;                             /* `private`: its output carries the unit's serial or a credential (a FILE, never pasted) */
};
/* the words: kind 0 = a line (OMCID_FID_L_*), 1 = a source ("recording", "firmware", "display", "text", "identity"); NULL past */
const char *omcid_fid_word(u32 kind, u32 i);

/*@ W1462 FV2: ONE BUILD of a device (omcid_library.h `builds`): the ME 7 version it is, and the device that presents it */
#define OMCID_BUILDS_MAX 8u          /* builds of one device, the default included */
#define OMCID_BUILD_MAX 14u          /* a build: an ME 7 version (14 bytes) */
#define OMCID_MIB_VALUES_MAX 16u     /* a build variant's values over its base's text (mib_values) */
struct omcid_build {
	const char *build, *name;
};

struct omcid_persona {
	const char *name, *label, *oem;
	u8  kind;                              /* OMCID_PK_* */
	u8  evidence;                          /* the persona's own (OMCID_PEV_*) */
	/* a DEVICE's selection */
	const struct omcid_persona_id *ids;
	u32 nids;
	/* a FAMILY's selection (where the model names none: R2) and what it shows */
	const char *const *maker_codes;        /* the serial maker codes (4 letters) */
	u32 nmaker_codes;
	const char *maker, *software;          /* a FAMILY's maker and its software's name */
	u8  answers;                           /* OMCID_ANS_*: how the family's dispatcher answers what the OEM ONT lacks (shown) */
	s8  answers_ev;                        /* its evidence, -1 = not stated */
	/* a FAMILY's `start_offset` {v: {OLT maker code: header | zero}} — the upstream grant scheme the OLTs of a
	 * maker start with (1 the header offset, 0 none): a STARTING HINT for the keeper (omcid_soe.c), never a lock */ /*@ W1447 part USO */
	struct { char olt[5]; u8 flag; } soe[4];
	u8  nsoe;
	/* a DEVICE's presented values and shape */
	const char *mib;                       /* the template text (read from mib_file); NULL = no template (the module's MIB) */
	u32 mib_len;
	const char *mib_file;
	/*@ W1462 FV2: THE BUILDS OF ONE DEVICE (omcid_profile.c THE BUILD RULE) — a base device's builds, the default first; a build
	 * variant's base device and its build (a variant's own text is its base's with its mib_values laid over: omcid_library.c) */
	const struct omcid_build *builds;
	u32 nbuilds;
	const char *build_of, *build;
	/* ITS CELLS — a model's identity (`cells`), a family's 257.2 — in PROFILE_FIELDS' order (ncells 0 = none) */ /*@ W1334 §5.5 */
	const struct omcid_cell *cells;
	u32 ncells;
	u16 router_cls;                        /* 11 / 329: P0's class (0 = the placement's own rule: the VEIP first) */
	u8  unsupported;                       /* OMCID_UNSUP_* (a model's; a family's is always DEFAULT) */
	bool dying_gasp;                       /* a reboot is announced with a Dying_Gasp (omng_line.h) */ /*@ TASKS #688 */
	struct omcid_policy policy;            /* the slots and behaviours it states (under fact_ev[OMCID_PF_POLICY]) */ /*@ W1334 §5.5 */
	bool policy_set;                       /* the layer states a policy (it is then the policy, whole) */
	/* the model states `unsupported` / `dying_gasp` itself
	 * (else the value above is the module's default), and the evidence of each fact that is one object in the library
	 * (policy, known_classes, success_classes, ext_lengths: OMCID_PEV_*; a refusal row and a class carry their own) */ /*@ W1189 (the status document's `from` and facts[].evidence) */
	bool unsupported_set, dying_gasp_set;
	u8  fact_ev[OMCID_PF__N];
	const struct omcid_persona_reading *readings;   /* a template device: ANI-G self-test readings after the five */
	u32 nreadings;
	const u16 *sink;
	u32 nsink;
	const struct omcid_lib_class *classes; /* a template device: its store-only classes; any persona: layouts / defaults /
						* the OEM's access of a modelled class's attributes */
	u32 nclasses;
	const struct omcid_persona_get *gets;
	u32 ngets;
	const u16 *me_types;
	u32 nme_types;
	/* THE ANSWER FACTS — each statement under its own evidence (a whole fact's in fact_ev[], a row's in the row): the resolver
	 * decides which are in force (omcid_profile.h R6) */
	const u16 *known;                      /* the OEM's class set, ascending (nknown 0 = none stated) */
	u32 nknown;
	const u16 *success;                    /* classes a strict family answers success though it lacks them (FiberHome's five) */
	u32 nsuccess;
	const struct omcid_refusal_row *refusals;
	u32 nrefusals;
	const struct omcid_ext_len *ext_len;   /* the OEM's extended answer lengths (next_len 0 = none) */ /*@ TASKS #745 */
	u32 next_len;
	/*@ ---- W1189, the library (above): filled by the loader, read by the resolver (omcid_config.c, omcid_profile.c: the
	 * rules R2-R4) and shown by the status document, whose base.key covers every one of them ---- */
	u32 leaves;                            /*@ MODEL `leaves` (W1334 §5.6, part O4b): bit k = the fact kind k (OMCID_PF_*) of its
						* family the model's own evidence shows does not hold for it — that statement of
						* the family is set aside (omcid_profile.h (A)); 0 = none */
	const char *family_name;               /* MODEL `family`: its OMCI software family, a family's name (NULL = none stated: the
						* serial's maker code names it) */
	u32 nlines;                            /* DEVICE `lines`: the lines it is proven on (the list's length) */
	bool pif;                              /*@ W1443 PF, DEVICE `provisional_in_force`: the owner's consent in data — its
						* model's provisional statements in force although the device is automatic
						* (omcid_persona_consents); never on a local profile */
	const char *pif_date;                  /* its date (YYYY-MM-DD); NULL = not stated */
	const struct omcid_fid *fid;           /*@ W1446 FL, DEVICE `fidelity`: a shipped device's (NULL = none compiled; a local profile
						* never carries one) */
	const char *based_on;                  /*@ W1446 FL: a profile document's `based_on.name` — the library device it was made from
						* (NULL = none stated): its fidelity is the one persona.json shows for it */
	u8  evidence_from;                     /*@ W1208, DEVICE `evidence_from`: what its facts were confirmed from, a set of
						* OMCID_PEF_* bits (0 = not stated; a local profile: always 0) — shown, never a rule */
	const char *const *operators;          /* DEVICE `operators`: who issues the model (the picker's grouping) */
	u32 noperators;
	const struct omcid_router_advice *advice;   /* DEVICE `router_advice` */
	u32 nadvice;
	const struct omcid_fixed_answer *fixed;     /* `fixed_answers` (a model's / a family's rows) */
	u32 nfixed;
	const u16 *absent;                     /* `absent_classes` (a model's / a family's fact), ascending */
	u32 nabsent;
	u8  ident_pad;                         /* DEVICE `ident_pad`: 0 = not stated, 1 = nul, 2 = space */
	/*@ DEVICE `cp_hw_ver_sync` (W1446 IDR): THE CARD-IDENTITY DERIVATION — per kind of gpon_keys.h gk_ucell_kind (5.4, 5.5, 6.3, 6.4,
	 * 6.5, 6.9) the source the original takes the value from (enum gk_card_src; GK_CS_NONE = as today), card_stated = the member is
	 * there (an object, or a preset word 0 | 1 | all: omcid_card_preset) */
	u8  card[6];
	bool card_stated;
	bool iop_set;                          /* DEVICE `iop_mask` stated */
	u32 iop_mask;
	const char *module_mib;                /* DEVICE `module_mib`: a template of /etc/mibs (exclusive with mib) */
	const char *uni_type, *veip_layout, *pon_slot, *ip_hosts;   /* DEVICE: the module template's options, each the option's
									 * own value (refused beside mib); NULL = not stated */
	bool local;                            /* DEVICE: a local profile (/etc/omci-ng/models/x_<name>.json) */
	/*@ W1299: the OEM table the device is built on (its `oem_tables` {id, sha256}: the table of that OEM binary gives its class
	 * set and class entries; NULL = none) — an export names it, never carries it. W1303: a library entry only NAMES it; the
	 * table document is read for the persona in force alone (omcid_library_attach: the resolver's base, oem_merged) */
	const char *oem_id, *oem_label;
	u8 oem_sha[32];
	bool oem_merged;                       /* the table's classes are in classes / known (an attached copy) */
	bool oem_known;                        /* its class set is the table's (not stated by the entry: an owner's folded rows are) */
	/* THE NAMED MODES of this layer document (a model's, a family's): the first whose `when` holds
	 * on the KEPT OLT is the mode in force — a model's fixed at each MIB build, a family's at once (omcid_olt.h omcid_mode_of);
	 * a class entry, a value refusal and a MIB text section ([mode A B]) name one. nmodes 0 = none; else 2-8, the last
	 * unconditional */ /*@ W1344 (W1334 step 4) */
	const struct omcid_mode *modes;
	u8  nmodes;
	bool modes_tab;                        /* the modes are its OEM table's (oem_tables: merged at the attach), not stated by the
						* entry (an export names the table, never writes them) */
	/*@ W1444 TM: cell 256.4's per-mode values (the cell's `modes`): what the OLT reads of the traffic management option in mode
	 * tm_mode[i] — by NAME (a table document's modes are merged at the attach, after the cells); omcid_persona_tm_presented */
	const char *tm_mode[8];
	u8  tm_mode_v[8];
	u8  ntm_mode;
	/* the `identify` list BESIDE the modes, in the document that states them (a table document's —
	 * taken at the attach with its modes —, a model's, a family's): 0-OMCID_IDENT_MAX rules; none without modes */ /*@ W1334 §5.4.1 (part I1) */
	const struct omcid_ident_rule *identify;
	u8  nidentify;
	const char *const *mib_unknown;        /* a DEVICE (`mib_not_known`): the modes whose MIB is NOT KNOWN — its text loads in
						* them as it is (persona.mode.mib_known) */
	u8  nmib_unknown;
	/*@ W1334 §5.3 3b (part M1b): the model states its own instances as ROWS (the index's `mib_rows`; model_id names their
	 * document, mib_rows/<model_id>.json beside the library). inst = that document parsed — on the attached copy alone
	 * (omcid_library_attach: the persona in force), NULL on a library entry and on a model without rows */
	const char *model_id;
	bool rows_named;
	const struct omcid_inst *inst;
	/*@ W1334 §5.6 (part O6b, the coordinator's ruling): a PROFILE DOCUMENT's `rows_in_force` — the evidence classes whose rows
	 * were in force where it was exported, and so are here (bit 0 model, bit 1 provisional). W1431 §4 (part O6d): a profile
	 * document states it beside its rows or does not load (omcid_library.c rows_named_of: one spelling), so rows_on_stated is
	 * true for every profile document's rows and false for a SHIPPED model's (no such member: every row applies, as for any
	 * model the owner picks by name) */
	bool rows_on_stated;
	u8 rows_on;
};

/* the persona the configured identity names (vendor / equipment = the option texts as read, NULL = absent), else NULL */
const struct omcid_persona *omcid_persona_match(const char *vendor, const char *equip);
/* the same, and *id (may be NULL) = the identity of its `match` that the texts matched */ /*@ W1153 */
const struct omcid_persona *omcid_persona_match_id(const char *vendor, const char *equip, const struct omcid_persona_id **id);
/* p's own `match` list names the configured identity (the texts as omcid_persona_match reads them): 1 yes, 0 no, -1 = p
 * is no device or names no identity of its own (ma5671a_own, the label devices) */ /*@ W1153 */
int omcid_persona_ids_match(const struct omcid_persona *p, const char *vendor, const char *equip);
/* an AUTOMATIC device — the configured identity chooses it: a match list and evidence model | maker (a local
 * profile's evidence is provisional). Any other device is chosen only by name (gpon.onu.persona): omcid_persona_match
 * passes it over, and the loader holds none of its facts back */ /*@ W1189 §1.2 */
bool omcid_persona_automatic(const struct omcid_persona *p);
/*@ W1443 PF: THE ONE CONSENT — the device's model's provisional statements are in force: it is not automatic (only a name chooses
 * it: whoever picks it consents), or its entry states `provisional_in_force` (the owner's decision, in data). Every reader of
 * "held while provisional on an automatic model" asks this (omcid_profile.c layers_set / holdable, omcid_present.c D7) */
bool omcid_persona_consents(const struct omcid_persona *p);
/*@ W1443 RT: THE CONSENT OF THE PERSONA IN FORCE for what is held while provisional on an automatic model and has no row of its own
 * to carry it — D7, a shown instance with value-unknown bytes (omcid_present.c): a profile document's is the one its export
 * wrote (rows_in_force naming `provisional`: omcid_profile.c writes it where the base consented, its provisional rows or not),
 * any other persona's omcid_persona_consents — so an export resolves as it was made (tools/corpus/profile_roundtrip.py); d = the
 * persona asked of (the one in force: omcid_persona_get(); an export's base) */
bool omcid_persona_consent_of(const struct omcid_persona *d);
/*@ W1443 SV / W1444 S4: a class whose row states SHOWN values over the module's own instance (11, 263, 264, 329: mib_rows
 * SHOWN_OVER_OWNED; omcid_library.c holds the one copy) */
bool omcid_shown_over_owned(u32 cls);
/* a DEVICE of the current library by name (a family's name answers NULL), else NULL */ /*@ W1153 */
const struct omcid_persona *omcid_persona_device(const char *name);
/*@ the FAMILY of the serial's 4-letter maker code (its maker_codes; the stick's own serial included: TASKS #707), else NULL */
const struct omcid_persona *omcid_persona_family_of(const char *prefix);
/* a FAMILY of the current library by its name (a model's `family`), else NULL */ /*@ W1189 (R2) */
const struct omcid_persona *omcid_persona_family_named(const char *name);
/* true = p carries its own MIB template (a SHAPE persona); false = an ANSWER persona, or none */
bool omcid_persona_shape(const struct omcid_persona *p);
/* a persona of the current library (omcid_library.h) by name, else NULL */
const struct omcid_persona *omcid_persona_find(const char *name);
/* the "persona:<name>" -p word of a persona's template (static storage) */
const char *omcid_persona_mib_word(const struct omcid_persona *p);
/*@ the running base's own template text (*len bytes) when word is "persona:<its name>" — by name (W1310 R3); NULL otherwise */
const char *omcid_persona_template(const char *word, u32 *len);

/* THE RUNNING PROFILE is omcid_profile.h's (omcid_profile_set: the daemon hands it the applied configuration's before
 * every MIB build, and after a reload that re-registers nothing); every accessor below reads it */
/* the record the status document shows, emptied (a MIB rebuild: omcid_mib.c mib_reset_ex; a change of the base) */
void omcid_persona_record_reset(void);
/* the BASE of the running profile: the device in force (NULL = none) */
const struct omcid_persona *omcid_persona_get(void);
/* true = the base's own template is the shape in force (omcid_profile.h R4): the OEM's upload decides (omcid_me_uni.c) */
bool omcid_persona_shape_in_force(void);
/* the rule in force for what the module cannot carry out (OMCID_UNSUP_*; R3: the custom profile's item `unsupported`, else the
 * model's, else the default policy) */
u8 omcid_persona_unsupported(void);
/* THE POLICY in force — the first layer in force gives it whole (a model's, else the family's unless the profile
 * answers by its own rule), each item of the custom profile's `list policy` replacing one slot or behaviour of it (omcid_profile.h
 * R5); omcid_persona_slot = one slot's
 * word (OMCID_UC_* / _AI_* / _GU_* / _TW_*; no persona: the module's own, 0) */ /*@ W1334 §5.5 */
const struct omcid_policy *omcid_persona_policy(void);
u8 omcid_persona_slot(u32 slot);
/* a BEHAVIOUR of the stock ONT in force (OMCID_PQ_*: the policy in force's behaviours) */
bool omcid_persona_quirk(u32 q);
/* the stock ONT's own facts about class cls (its classes entry: layout, defaults, the access of a modelled
 * class's attributes) — the model's, else the family's unless the profile answers by its own rule — with the owner's
 * gpon.onu.persona_attr rows of that class laid over it (R5); NULL = none */ /*@ TASKS #735 / #736 */
const struct omcid_lib_class *omcid_persona_class_fact(u16 cls);
/* the class entries in force that state a service (`service`), each once (-> the count into out, at most max), and
 * whether class cls is one (the placement's trigger) */ /*@ W1447 part FH */
u32  omcid_persona_service_classes(const struct omcid_lib_class **out, u32 max);
/* the upstream scheme a family in force states for OLT maker olt (4 characters): 1 header, 0 zero, -1 none */ /*@ W1447 part USO */
s8   omcid_persona_soe_default(const char *olt);
bool omcid_persona_service_class(u16 cls);
/*@ TASKS #736, W1334 §5.6 (part O2): ME 7 instance img's flags IN FORCE (the cell loop's 7.img.2-4: the custom profile's, else
 * the model's picture) and the model picture's version, laid over *out — the unit's own picture of the image on the way in;
 * false = no cell of the image is in force */
bool omcid_persona_swimage(u32 img, struct omcid_persona_swimg *out);
/*@ W1342, W1334 §5.6 (part O2): ME 7 cells of image img IN FORCE (attributes 5 / 6: the custom profile's, else the model's) into
 * *out; false = neither */
bool omcid_persona_swcells(u32 img, struct omcid_persona_swcell *out);
/* p's cell of that coordinate (an ME's one instance: inst 0), else NULL — and a number cell's value */ /*@ W1334 §5.5 */
const struct omcid_cell *omcid_persona_cell(const struct omcid_persona *p, u16 cls, u16 inst, u8 attr);
u32 omcid_cell_num(const struct omcid_cell *c);
/* p's cells are an ME 7 PICTURE: the three flags (7.I.2-4) of both images values */
bool omcid_persona_picture(const struct omcid_persona *p);
/*@ W1334 §5.3 THE CLOSURE (part M2; W1342, step 2, for a model with no rows): "the stock ONT lacks this instance" — the request
 * naming instance inst of class cls, which the module neither holds nor stored, is evidence the OEM lacks it (its
 * absent_instance_5 then answers 5, omcid_accept.c); otherwise there is no such evidence and the default policy answers (W1079).
 * True iff a statement IN FORCE decodes the class (a line of the model's own text in force — a model with no rows: its text the
 * shape, every class; rows beside a text: that text the shape —, a row, not_created; or, where the rows are the model's whole
 * statement, not_decoded is empty and nothing of the model's mib is held, any class)
 * AND no row in force gives the id (a listed id in the mode in force; under `parent`, the id of an existing parent of mib that
 * except_ids does not name). An engine-owned row's ids are kept: a request naming one the module lacks is the default policy's */
bool omcid_persona_instances_closed(struct mib *mib, u16 cls, u16 inst);
/* A MODEL'S ANSWER RULE NEVER REFUSES AN INSTANCE ITS OWN ROWS STATE — true iff a row in force
 * gives the id (the closure's reading) and the module does not hold the instance (mib_me_find). Under the model's own answer rule
 * such an instance ANSWERS EVERY REQUEST AS A HELD INSTANCE OF ITS CLASS DOES (the stock ONT holds it): its values are the default
 * policy's store (omcid_accept.c: the Get family and the Sets its class takes — the class's initial image on the one layout the
 * probe uses, a write kept), every other request the dispatcher's as on a held instance (omcid_accept_unheld_answer: a Create 7,
 * a request the class has no handler for 2, one its handler would carry out 1), and what it refuses the model's rule answers
 * (omcid_persona_answer) as a held instance's refusal. No rows in force: false */ /*@ W1435 §2.3 (part M32 (2); part M33) */
bool omcid_persona_row_unheld(struct mib *mib, u16 cls, u16 inst);
/*@ W1334 §5.3 THE ENGINE-OWNED CLASSES (262, 277, 278, the UNI 11 / 329, the LCT UNI 83, the self-description 287-289: never
 * made from a row) and
 * the classes the module's own code makes beside a parent (46; 79, 48, 49, 50; 303, 304) — ONE table each (omcid_persona.c) */
bool omcid_engine_owned(u16 cls);
bool omcid_module_made(u16 cls);
bool omcid_module_keeps(u16 cls);   /*@ engine-owned, module-made or a handler group's (W1334 part M15: the one predicate) */
/*@ W1334 §5.3 THE SHAPE `values` (W1420 L1b; part M9): THE MODULE GIVES class cls — it is engine-owned, or the model in force
 * lists it DECODED IN ITS IDS ALONE (its rows document's ids_alone): no row of it made, no companion of it made and none of its
 * bytes laid on the module's own, no image laid on an instance of it, omcid's class never replaced for it. ONE predicate, at
 * those four sites (omcid_persona.c) */
bool omcid_persona_module_gives(u16 cls);
/*@ W1334 §5.3 (part M2): the running model states class cls IN FORCE through its rows (a row of the class in force, in any mode;
 * its not_created while every row is in force) — what registers, under a model whose rows are its whole statement, its own class
 * for a number omcid HAS (`replaces`) and its class for the MIB alone (omcid_persona_class). W1435 §1.1 (part M32 (1)): A CLASS
 * ENTRY GIVES A CLASS, A ROW AN INSTANCE — a class omcid has no layout of is registered from the model's class entry whatever
 * its rows state, hold or leave out */
bool omcid_persona_inst_states(u16 cls);
/*@ W1431 §1.2-1.3 (part M27): THE MODEL'S ROWS ARE ITS WHOLE STATEMENT OF INSTANCES — d states rows (its attached copy holds
 * them) that do not stand beside a MIB text (their document's beside_text: what the SOURCE states, so an exported copy without
 * the text says it too). ONE predicate: the closure (omcid_persona.c inst_whole, inst_decodes), the registration (model_gives,
 * keeps_driven) and the build's validator (omcid_library.c rows_drive_clash) */
bool omcid_persona_rows_whole(const struct omcid_persona *d);
/*@ THE BUILD (§5.3 THE MECHANISM "The build"; omcid_mibfile.c): whether the MIB lays a template line of class cls — of the model's
 * generated text (model_text: every class but one the module gives) or of the template of the shape in force (a class the
 * module gives, or one no statement in force decodes) — always true under a model without rows; and the generated text of evidence ev
 * (OMCID_PEV_MODEL / _PROVISIONAL) while its rows are in force (else NULL; *len its bytes) */
bool omcid_persona_inst_line(u16 cls, bool model_text);
/* ... and of a template line the class test passed, its instance inst — read AFTER the owner's transform (its slot): a class in
 * its ids alone lays the line iff a row in force gives that id (the closure open); every other class, and an engine-owned one
 * whatever the rows' ids (their ids are the engine's index), the line as the class test said (part M9) */
bool omcid_persona_inst_line_at(struct mib *mib, u16 cls, u16 inst);
/* A ROW'S UPLOAD STATEMENT FOLLOWS ITS ID — the template line of a class in its ids alone, laid at an id a
 * list row in force gives, is hidden (never uploaded) where that row states `not_uploaded` in the mode in force (its
 * `not_uploaded_in`, else every mode); never an engine-owned class. Read once, at the laying (omcid_mibfile.c parse_line) */ /*@ W1435 §3.2 (part M32 (3)) */
bool omcid_persona_row_hides(u16 cls, u16 inst);
/*@ W1440 S3 (omcid_present.c): the model's list rows for the presentation table — row i in force and in the mode in force (else
 * NULL), *hidden its upload statement in that mode; _nrows the rows the model states (0 = none / no model) */
u32 omcid_persona_inst_nrows(void);
const struct omcid_inst_row *omcid_persona_shown_row(u32 i, bool *hidden);
/*@ W1334 §5.8 part M14 (ii): THE MODEL'S SLOT — of profile p's base, the slot of its row in force (R6's test, in the mode its next
 * MIB build takes) of the UNI class cls the module runs: the slot of the row's first id whose port is 01, slot 1 included (part
 * M25); -1 = no such row or id (the shape step: omcid_config.c) */
struct omcid_profile;
int omcid_persona_row_slot(const struct omcid_profile *p, u16 cls);
const char *omcid_persona_inst_text(u8 ev, u32 *len);
/*@ W1334 §5.3 THE MECHANISM "`parent`" (part M3a; omcid_persona.c THE COMPANIONS A ROW MAKES): a `parent` row in force, in the
 * mode in force, of a class neither engine-owned nor made by the module's own code, makes its companion — the parent's id, the
 * row's values its image, the class's own init on it — beside each parent that except_ids does not name, and deletes it with
 * the last parent that gives it. _made: parent (cls, inst) now stands in the MIB, made by an OLT's Create (omcid_dispatch.c);
 * _build: beside every parent the build left (omcid_mib.c mib_reset_ex, after the template, the capabilities and the LCT ME);
 * _gone: parent (cls, inst) was deleted from the MIB (omcid_mib.c mib_me_delete_ex). No row in force: nothing */
void omcid_persona_companions_made(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst);
void omcid_persona_companions_build(struct omci_ctx *ctx, struct mib *mib);
void omcid_persona_companions_gone(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst);
/*@ W1334 §5.3 THE BINDING "A companion" (parts M3b, M6; omcid_persona.c THE MODULE'S OWN COMPANIONS): me is a companion the
 * module's own code made (MODULE_MADE); ONE predicate says where a `parent` row in force gives it, the model's bytes — the class's
 * defaults under the row's values (THE CLASS'S INITIAL IMAGE, below) — laid over img, never handed to a handler. _lay: AT THE
 * MAKING, into its stored image (img = me->data, after the module's create: the three making sites of omcid_me_bridge.c /
 * omcid_me_misc.c). _present: AFTER EACH REWRITE, into what the module's code computed for it to present — called where every
 * getter is run from (THE ACCESSOR: omcid_mib.c omcid_me_data_read and the upload's me_copy; the misc group's one get-hook
 * site), at the attributes the OLT cannot write; a class's getter or Get hook never calls it. _hidden: no row in force gives it
 * and its class is decoded — the module's alone: not uploaded, an OLT request other than a Create naming it answered as for an
 * instance the stock ONT lacks. No rows: none of the three */
void omcid_persona_companion_lay(struct mib *mib, const struct me *me, u8 *img);
void omcid_persona_companion_present(struct mib *mib, const struct me *me, u8 *img);
bool omcid_persona_companion_hidden(struct mib *mib, const struct me *me);
/*@ W1334 §5.3 THE BINDING "THE CLASS'S INITIAL IMAGE" (parts M4b, M4e; omcid_persona.c, the rule as built): ONE mechanism.
 * _image_of — class entry lc's defaults over img (an instance of class k, number cls, id inst) at every attribute the entry
 * states a default for but those of keep, a cell coordinate, a table attribute and one k holds at another width, each read
 * where the loader laid it (lc->def_on: THE ENTRY KEEPS ITS LAYOUT); returns the attributes laid (lc NULL or without
 * defaults: none). _image_lay — the class entry in force's image (the instance's own class's entry where it is the model's,
 * else the entry the Create's layout is read from), never on an engine-owned class: IN FORCE WITH THE ENTRY (W1418 B5 — no
 * second gate). Its callers: (a) omcid_dispatch.c, an OLT's Create, once the instance is made and before its class's handler
 * parses the content; (b) a row's instance before it is made — _row_image (omcid_mibfile.c, a line of the model's generated
 * text: keep = what the row of (cls, inst) names) and the mechanism's companion; (c) a module-made companion, under the row's
 * values, at the making (_companion_lay) and after each rewrite (_companion_present) — (b) and (c) act only for a row in force
 * (their own test).
 * The default policy (omcid_accept.c acc_image) reads _image_of for the probe of an instance nobody created and the store of
 * a Create it keeps */
u16 omcid_persona_image_of(const struct omcid_lib_class *lc, const struct me_class *k, u16 cls, u16 inst, u16 keep, u8 *img);
u16 omcid_persona_image_lay(const struct me_class *k, u16 cls, u16 inst, u16 keep, u8 *img);
void omcid_persona_row_image(const struct me_class *k, u16 cls, u16 inst, u8 *img);
/* the class registered for class_id is the model's FOR THE MIB ALONE (a row in force names it and no table
 * of the mode in force holds it): stored and uploaded, every OLT request naming it answered as for a class the stock ONT does
 * not know (omcid_dispatch.c, omcid_mib.c mib_copy_ex) */ /*@ W1334 §5.3 (part M2) */
bool omcid_persona_mib_alone(u16 class_id);
/* the running device's extra ANI-G self-test readings (count; *out the array) */ /*@ TASKS #736 */
u32 omcid_persona_readings(const struct omcid_persona_reading **out);
/* true = the profile in force answers by its own rule (strict / promiscuous): the default policy stands aside */
bool omcid_persona_replaces_policy(void);
/* the default policy's facts of the profile in force (the owner's rows first, then the model's, then the family's):
 *   omcid_persona_known      false = the stock ONT lacks this class (an owner's gpon.onu.persona_class row says so; else a
 *                            class set is stated and the class is outside it and not one of its success classes, or an
 *                            absent_classes list names it): omcid's own answer stands, nothing is faked or stored
 *   omcid_persona_refusal    the refusal row for this request, else NULL
 *   omcid_persona_layout     the layout + defaults for a faked Get of this class, else NULL */
bool omcid_persona_known(u16 cls);
/* the persona in force STATES the class — the owner's persona_class row says present, or a class set in force names it
 * explicitly (no class set = nothing stated, whatever omcid_persona_known assumes): what registers a persona capability
 * (struct omcid_group.persona_gated, omcid_me_onu3g.c) */ /*@ W1303 */
bool omcid_persona_states(u16 cls);
/*@ THE ANSWER WORD DECIDES ANSWERS; THE UPLOAD IS THE INSTANCES' (W1293; W1334 part C6, W1427 V2): true = no ME of class cls is in
 * a MIB upload (mib_copy_ex) or shown as uploaded (the read-out) — ONE rule. It holds where the policy answers a class outside the
 * stock ONT's class set by a word of its own (unknown_class 4: CIG's MecMgr, a class outside libmib's tables; 0: the household
 * ONT, done with nothing) AND the model in force gives the class no instance: no row in force states it, and its not_decoded
 * does not name it while the statement is whole. The stock ONT uploads what it makes, whatever its dispatcher answers: a class
 * its rows state (the household ONT's 277 / 278) or not_decoded names (its 264) is uploaded though a request naming it is
 * answered by the word. MEs the module keeps for itself where no model gives the class (48 / 79 beside each bridge port under
 * the G-010G-R's text) stay in its MIB and out of the upload. No word (the default policy's rule): nothing is held out by it */
bool omcid_persona_class_denied(u16 cls);
/*@ W1334 C5: an OLT request of ACTION naming CLS, a class outside the stock ONT's class set (omcid_persona_known false), that the
 * policy answers by a word of its own (omcid_policy_unknown_word: 4, or 0 = done with nothing): true + *word (OMCID_UC_4 /
 * OMCID_UC_0); false = the module's own answer (no word, or a class the stock ONT has) */
bool omcid_persona_unknown(u16 cls, u8 action, u8 *word);
const struct omcid_refusal_row *omcid_persona_refusal(u16 cls, u8 action);
const struct omcid_lib_class *omcid_persona_layout(u16 cls);
/*@ W1189 (R5): THE FIXED ANSWER of this OLT request — an owner's gpon.onu.persona_answer row, else a fixed_answers row of the
 * model, else of the family (in each the most specific matching row: the instance's own before the class-wide one, and at
 * each a row naming the request's attribute MASK before one naming none — W1208): true + *result; *row = the owner's
 * row that answered (NULL = a library fact). mask = the request's attribute mask (its content's first two bytes; 0 for a
 * request that carries none): a row with a mask matches only that mask. The dispatcher answers with it before every other
 * path, nothing carried out */
struct omng_prow;
bool omcid_persona_fixed(u16 cls, u8 action, u16 inst, u16 mask, u8 *result, const struct omng_prow **row);

/*@ the class the MIB registers FIRST for class_id under the running persona (a sink's stand-in, a persona class), else NULL;
 * omcid_persona_class_at walks the persona's own classes (for registration). THE REGISTRATION (omcid_persona.c model_gives,
 * W1435 §1.1-1.4): a class entry in force gives its class where omcid has no layout of the number — under every model, its rows
 * whatever they state; a number omcid has is given a layout of the model's (`replaces`, the MIB alone) by a model whose rows
 * are its whole statement only where they state the class in force, by every other model always; a class the module keeps,
 * never */
const struct me_class *omcid_persona_class(u16 class_id);
const struct me_class *omcid_persona_class_at(u32 i);
/*@ true = class_id is one of the running persona's store-only classes (a sink, or a class of its own — never a DERIVED class,
 * which keeps omcid's handlers: W1334 part M18): an ME associated with it is stored, never driven (omcid_me_vlan.c
 * evcd_update), and the OLT's write on it is kept (omcid_asked.c) */
bool omcid_persona_sink(u16 class_id);
/*@ W1444 TM: the model's cell 256.4 value for the mode in force (its `modes`), else -1 — what the OLT reads, set at the ONU-G init */
int  omcid_persona_tm_presented(void);
/*@ W1297, W1344: an entry of persona q is IN FORCE for this session — its mode is q's mode in force (omcid_mode_of) and its
 * `when` holds on the OLT-G row of the live MIB (omcid_olt_row: the release; NULL = every release) */
bool omcid_persona_when(const struct omcid_persona *q, const struct omcid_lib_class *lc);
/* class_id has entries for several OLT releases in the running profile (the dispatcher re-points the MIB's class to the
 * one in force before an OLT request: omcid_dispatch.c) */ /*@ W1297 */
bool omcid_persona_variants(u16 class_id);
/*@ W1299 F2: the entry such a class registers at the MIB build (omcid_persona_class_at's pick), else NULL — every rebuild
 * (mib_reset_ex) restores it before the template loads */
const struct me_class *omcid_persona_class_build(u16 class_id);
/* the running profile's library entry whose class cls is (an ME's me->cls of a persona class), else NULL */ /*@ W1297 */
const struct omcid_lib_class *omcid_persona_lib_of(const struct me_class *cls);
/* the MIB build registers the running base's classes — it HOLDS that base until the next build, and until then the class
 * identity lookups (omcid_persona_class, _class_build, _variants, omcid_persona_lib_of) read that base while every live fact is the
 * running profile's newest base, so every class pointer of the MIB is live memory and an entry (omcid_mib.c mib_register_classes
 * calls it first).
 * omcid_persona_mib_unbind: the MIB is being rebuilt (omcid_rereg_teardown) — the next profile's base takes over */ /*@ W1310 */
void omcid_persona_mib_bind(void);
void omcid_persona_mib_unbind(void);
/* P0's class for the placement (0 = no persona rule) */
u16 omcid_persona_router(void);
/* ME 287 attribute 1 under the running persona into buf: the bytes, or 0 = no persona list (omcid's own) */
u32 omcid_persona_me_types(u8 *buf, u32 cap);

/* the dispatcher's last step before a response is framed (OLT frames only): under OMCID_UNSUP_SUCCESS, a Create / Delete /
 * Set / Get / Set table whose result is not 0 is answered 0 with every other content byte 0, a write bumps the MIB data
 * sync, and a write on what the module lacks goes into the engine's record (omcid_accept_record, part C7); with no persona, the
 * default policy's answer (omcid_accept_answer); true = the answer was rewritten. Every rewrite is noted
 * (omcid_persona_record_render: persona.accepted[] / refused[]). */
bool omcid_persona_answer(struct mib *mib, const struct omci_msg *m, struct omci_rsp *r);
/* the dispatcher's last step before an OLT frame's answer is framed — an EXTENDED answer takes the content length
 * the persona in force states for it (ext_lengths above); a baseline answer, or no persona stating them, is left as built */ /*@ TASKS #745 */
void omcid_persona_ext_shape(const struct omci_msg *m, struct omci_rsp *r);
/*@ W1164: the OEM's VALUE refusal of an OLT Set (the class facts' `refuse`, the model's or the family's: omcid_persona_class_fact)
 * — the first rule an attribute of the request's mask meets, in attribute order, gives its result; -1 = none, or the content is
 * too short to read the value (the handler answers). A rule naming a mode holds only in that mode of the persona stating it
 * (W1344: omcid_mode_of — the Huawei HGU's battery-backup rule on its own maker's OLT, the huawei engine's mode `huawei`).
 * A match marks the frame: the dispatcher takes the mark (omcid_persona_value_take: true once, then cleared), keeps the answer
 * (no answer rule rewrites the OEM's refusal) and records it as the OEM's refusal */
s16  omcid_persona_value_refusal(const struct me *me, const struct omci_msg *m);
bool omcid_persona_value_take(void);
/* the record of a request answered done without being carried out (the result omcid's own path would have answered) */
void omcid_persona_note(const struct omci_msg *m, u8 result);

/* ---- THE RESOURCE REFUSAL (the rules above; omcid_accept.c) ---- */
enum { OMCID_RES_NONE = 0, OMCID_RES_DRIVER = 1, OMCID_RES_MEMORY = 2, OMCID_RES_MIB = 3 };
void omcid_resource_begin(void);          /* the dispatcher, at each OLT frame: no cause */
void omcid_resource_mark(u8 cause);       /* a driver request failed / a table could not grow / the MIB is full (first wins) */
u8   omcid_resource_cause(void);          /* the cause marked since the frame began (OMCID_RES_NONE = none) */
/* the owner's record of resource refusals (every mode): one entry per (class, instance, action), the oldest giving way */
#define OMCID_PERSONA_REFUSALS 16u
struct omcid_persona_refusal {
	u16 cls, inst;
	u8  action, result, cause;   /* the result answered by the class (what the OLT got unless a promiscuous persona) */
	u32 count, last_s;
};
u32 omcid_persona_refusals(const struct omcid_persona_refusal **out, u32 *total);

/* ---- THE DEFAULT POLICY's store (omcid_accept.c; the rules above). Under a model's own answer rule, only at an id a row in force
 * gives that the module does not hold (omcid_persona_row_unheld); the table rows of a class of the model's own in every mode ---- */
/* before the dispatch: a request on a STORED entity (created by the OLT, or configured only) answered from the store; true =
 * answered (rsp staged). A probe of a configured-only entity and every request the store does not hold: false */
bool omcid_accept_serve(struct omci_ctx *ctx, struct mib *mib, const struct omci_msg *m, struct omci_rsp *rsp);
/* after the handler, on an ME the module has: a Set it accepted ends what was held for those attributes, its Delete ends the
 * entry, an OLT Get reads the held values — true = the answer now carries a held value (the ledger's `kept`, omcid_asked.h) */
bool omcid_accept_after(struct mib *mib, struct me *me, const struct omci_msg *m, struct omci_rsp *rsp);
/* a refused configuration request: stored and answered done (true), or an exception (false: the answer stands) */
bool omcid_accept_answer(struct mib *mib, const struct omci_msg *m, struct omci_rsp *rsp);
/* the frame's write was KEPT by the store (the ledger's `kept`, omcid_asked.h) */ /*@ W1334 part M33 (N1) */
bool omcid_accept_took(void);
/* the profile in force answers done a write of class cls (action) that the class refuses (a `success` rule; the
 * default policy but for its class-level exceptions) — false under a `refuse` rule (the engine's carry rules, omcid_me_datapath.c) */ /*@ W1439 part FHB */
bool omcid_accept_answers_done(u16 cls, u8 action);
/* the answer the dispatcher gives, before the store and the class, at an instance a row in force states that
 * the module does not hold (under the model's own answer rule), k its registered class: 7 to a Create, 2 to a request k has no
 * handler for, 1 to one whose handler would carry something out there; 0xff = the store's (the Get family and the Sets) */ /*@ W1334 part M33 (D2) */
u8   omcid_accept_unheld_answer(const struct me_class *k, u8 action);
/* the rows the store keeps of a table attribute — the table copy of a class of the model's own and of the
 * model's stand-in (omci_tbl_class.copy) —, a row the OLT wrote into one of an ME the module HOLDS (-1: the memory floor), and
 * the ME gone (mib_me_delete_ex) */ /*@ W1334 part M33 (D4) */
enum omci_result omcid_accept_tbl_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size);
int  omcid_accept_rows_put(u16 cls, u16 inst, u8 attr, const u8 *v, u32 len);
void omcid_accept_rows_gone(u16 cls, u16 inst);
void omcid_accept_reset(void);                    /* a MIB rebuild: the store is emptied (mib_reset_ex) */
u32  omcid_accept_stored(u32 *full);              /* entries held now; *full = requests the store had no room for */
int  omcid_accept_kind(u16 cls, u16 inst, u16 *held);   /* the tests: 0 none, 1 created, 2 configured, 3 held (an entry that
                                                         * ANSWERS: a record-only one reads 0 — the dispatcher's test too) */
/* THE RECORD under a model's own `success` rule — called by omcid_persona_answer once that rule answered
 * the OLT's write 0 (res: the module's own result); records what the default policy would (CREATED / CONFIGURED on what the
 * module lacks), RECORD ONLY: it answers nothing. The tests' view of it: 0 none, 1 created, 2 configured; *rec record only */ /*@ W1430 (f), W1440 part C7 */
void omcid_accept_record(struct mib *mib, const struct omci_msg *m, u8 res);
int  omcid_accept_recorded(u16 cls, u16 inst, bool *rec);
/* the placement's read of a CREATED entry (R5, omcid_place.c): the next of class cls after prev (NULL = the first); its table
 * rows of attribute attr in arrival order (row i, *len its size; NULL past the last) */
const struct me *omcid_accept_created_next(u16 cls, const struct me *prev);
/* the same over CREATED and CONFIGURED entries (the values the OLT wrote where the module holds no instance) */ /*@ W1447 part FH */
const struct me *omcid_accept_written_next(u16 cls, const struct me *prev);
const u8 *omcid_accept_row_at(const struct me *me, u8 attr, u32 i, u32 *len);
/* an entity of class cls the OLT created or configured is stored (any layout) — the placement's SIP test */ /*@ TASKS #717 (W1123) */
bool omcid_accept_class_held(u16 cls);
/* the next CONFIGURED entity of class cls after instance prev (-1 = the first; -1 past the last), *admin its
 * attribute 1 as the OLT wrote it (-1 = never) — the placement's RF video service */ /*@ W1090 (TASKS #700) */
s32 omcid_accept_configured_next(u16 cls, s32 prev, s32 *admin);

/*@ the status document's `persona` member is omcid_profile.c's (omcid_profile_render, STATUS_SCHEMA.md §24); the record's
 * members of it — accepted_unapplied, accepted[], refused_total, refused[] — are rendered here */
void omcid_persona_record_render(const struct omcid_rb_ops *rb);
/* the evidence of a whole fact `kind` of q (a row carries its own; a model's plain fields have its entry's) */ /*@ W1372 */
u8 omcid_persona_fact_ev(const struct omcid_persona *q, u8 kind);
/* persona.facts[].kind of OMCID_PF_* (its PROFILE_FACTS row's kind), and the kind word of a router advice row (OMCID_RA_*) */ /*@ W1189 */
const char *omcid_persona_fact_name(u8 kind);
const char *omcid_persona_advice_name(u8 kind);
/*@ the record of promiscuous answers (for the tests and the document): entries kept, total rewrites. One entry per (class,
 * instance, action); at the cap the entry whose newest request is the OLDEST gives way (W1071: the record outlives MIB resets
 * and re-registrations — only a persona change clears it — so a full table must keep the current set-up's requests, which the
 * Connection assistant reads; the total still counts every one) */
#define OMCID_PERSONA_NOTES 32u
struct omcid_persona_note {
	u16 cls, inst;
	u8  action, result;   /* the request's action and the result omcid would have answered */
	u32 count;
	u32 last_s;           /* the newest one, on omcid's monotonic clock in s (omci_stats.json's: mib.last_reset_s) */ /*@ W1071 */
};
/* the record's clock (monotonic ms; omcid's loop sets the same one as the OMCI counters'). NULL (the unit tests unless they set
 * one) = every last_s 0 */
void omcid_persona_clock_set(u64 (*now_ms)(void));
/* a Get naming attributes the ME does not have
 * answers 0 with the SUPPORTED subset — the request's mask cut to them before the handler runs (the dispatcher). Returns
 * mask itself when the running persona is not promiscuous */ /*@ W1065 (DATA, the FGW6's Get, bin/omcid 0x18854 promiscuous arm @0x18a2c) */
u16 omcid_persona_get_mask(const struct mib *mib, const struct me *me, u16 mask);
void omcid_persona_note_get(const struct omci_msg *m, u16 dropped);   /* the owner's record of such a Get */
u32 omcid_persona_notes(const struct omcid_persona_note **out, u32 *total);

/* the persona classes' Get (generated tables name it): the stored image with `gets` presented */
enum omci_result omcid_persona_cls_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				       struct omci_rsp *rsp);

#endif

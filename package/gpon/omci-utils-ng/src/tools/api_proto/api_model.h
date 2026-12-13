/* SPDX-License-Identifier: GPL-2.0-only */
/*@ api_model.h — the TRANSPORT-NEUTRAL stand-in for omcid's MIB behind the three API prototypes (D32 §3b measurement,
 * port_scoping/omcid_build/API_TRANSPORT_MEASUREMENT.md). Not omcid code: a fixed table of fake MEs, so every transport
 * serialises the SAME data and the measurement compares transports, not models.
 *
 *   me.get   {"n":N}                                        -> the first N MEs (16 ≈ 4 KB of JSON, 256 ≈ 64 KB)
 *   me.set   {"class":C,"instance":I,"attribute":"name","value":V} -> {"class","instance","attribute","old","value"}
 *   event.emit {"n":N}                                      -> N "mib_change" events published, reply {"sent":N}
 *
 * The model is PURE C (no rt SYS call); each transport owns its own encoding (blobmsg or JSON text).
 */
#ifndef API_MODEL_H
#define API_MODEL_H

#include "base/base.h"

#define PME_MAX   8192u    /* 8192 MEs ≈ 2 MB of JSON: room to test past ubus's 1 MiB message limit */
#define PME_NATTR 8u

struct pme {
	u16 cls, inst;
	u8 name_idx;
	u32 attr[PME_NATTR];
};

struct pev {               /* one MIB-change event */
	u32 seq;
	u16 cls, inst;
	u8 attr;
	u32 value;
};

extern const char *const pme_attr_name[PME_NATTR];
const char *pme_name(const struct pme *m);
void model_init(void);
u32 model_count(void);
const struct pme *model_at(u32 i);
/* 0, -1 no such ME, -2 no such attribute; *old receives the previous value */
int model_set(u32 cls, u32 inst, const char *attr, u32 value, u32 *old);
int model_attr_index(const char *attr);
void model_next_event(struct pev *e);

#endif

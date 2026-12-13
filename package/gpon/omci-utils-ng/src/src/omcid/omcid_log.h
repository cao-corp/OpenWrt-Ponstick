/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_log.h — OUR omcid's OMCI log (TASKS #632 N2.6; the writer: omcid_sys_log.c, the format: src/common/omci_log.h).
 * The record points call omio_record (src/omcid/omcid_hook.h); omcid itself only tells the writer who is making messages
 * now and whether to record. */
#ifndef OMCID_LOG_H
#define OMCID_LOG_H

#include "base/base.h"

/* origin = omcid's MIB origin of the moment (struct mib .origin, OMCID_ORIGIN_*): an upstream record's "who made it" */
void omcid_log_origin_ref(const u8 *origin);
/* gpon.onu.omci_record: false = nothing is recorded from now on (the header's `enabled`) */
void omcid_log_enable(bool on);

#endif

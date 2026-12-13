/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_service.h — ONE SERVICE AS PROCD SEES IT (omng_service.c, W1334 part R4b): the one reader of `omng agent get service:`
 * and `config_onu service_state` (what the agent API's journal, agent.uc, reads — never through the API's door). */
#ifndef OMNG_SERVICE_H
#define OMNG_SERVICE_H
#include "str/str.h"

#define OMNG_SVC_OK      0
#define OMNG_SVC_USAGE   1     /* not a service name */
#define OMNG_SVC_REFUSED 2     /* procd did not answer and no init script, or no such service: sb carries the error */
/* NAME (a procd service, or the program one of its instances runs: omcid -> omcid.sh) as JSON members appended to sb:
 * ,"ok":true,"value":{service, init_script, state, instances, running, procd} | ,"ok":true,"value":{…,"state":null,"note"} (procd
 * did not answer, the init script exists) | ,"ok":false,"error":TEXT. root = the prefix of /bin/ubus and /etc/init.d ("" on the
 * unit) */
int omng_service_read(strbuf *sb, const char *root, const char *name);
#endif

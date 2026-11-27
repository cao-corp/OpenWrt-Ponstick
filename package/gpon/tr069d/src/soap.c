/* SPDX-License-Identifier: GPL-2.0-only */
#include "tr069d.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct sbuf {
	char *buf;
	size_t cap;
	size_t len;
};

static void sb_appendf(struct sbuf *sb, const char *fmt, ...)
{
	if (sb->len + 1 >= sb->cap)
		return;
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(sb->buf + sb->len, sb->cap - sb->len, fmt, ap);
	va_end(ap);
	if (n > 0) {
		size_t add = (size_t)n;
		if (sb->len + add >= sb->cap)
			sb->len = sb->cap - 1;
		else
			sb->len += add;
	}
}

static void sb_append_xml_esc(struct sbuf *sb, const char *s)
{
	for (const char *p = s ? s : ""; *p; p++) {
		switch (*p) {
		case '&': sb_appendf(sb, "&amp;"); break;
		case '<': sb_appendf(sb, "&lt;"); break;
		case '>': sb_appendf(sb, "&gt;"); break;
		case '"': sb_appendf(sb, "&quot;"); break;
		case '\'': sb_appendf(sb, "&apos;"); break;
		default:
			if (sb->len + 1 < sb->cap) {
				sb->buf[sb->len++] = *p;
				sb->buf[sb->len] = '\0';
			}
			break;
		}
	}
}

/* Minimal XML tag extractor (namespace-prefix tolerant, e.g. <cwmp:ID> or <ID>) */
static const char *xml_find_tag_open(const char *xml, const char *local_name,
				     const char **body_start)
{
	size_t nlen = strlen(local_name);
	const char *p = xml;
	while ((p = strchr(p, '<')) != NULL) {
		p++;
		if (*p == '/' || *p == '?' || *p == '!')
			continue;
		const char *name = p;
		while (*p && *p != '>' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' && *p != '/')
			p++;
		const char *colon = memchr(name, ':', (size_t)(p - name));
		const char *loc = colon ? colon + 1 : name;
		size_t loc_len = (size_t)(p - loc);
		if (loc_len == nlen && strncmp(loc, local_name, nlen) == 0) {
			const char *gt = strchr(p, '>');
			if (!gt)
				return NULL;
			if (body_start)
				*body_start = gt + 1;
			return name - 1;
		}
	}
	return NULL;
}

static bool xml_extract_text(const char *start, const char *end_limit,
			     const char *local_name, char *out, size_t out_sz)
{
	const char *body = NULL;
	const char *open = xml_find_tag_open(start, local_name, &body);
	if (!open || (end_limit && open >= end_limit))
		return false;

	/* Self-closing tag? */
	if (body - 2 >= open && body[-2] == '/') {
		out[0] = '\0';
		return true;
	}

	/* Find matching closing tag </...local_name> */
	const char *p = body;
	size_t nlen = strlen(local_name);
	while ((p = strstr(p, "</")) != NULL) {
		if (end_limit && p >= end_limit)
			return false;
		const char *cn = p + 2;
		const char *gt = strchr(cn, '>');
		if (!gt)
			return false;
		const char *colon = memchr(cn, ':', (size_t)(gt - cn));
		const char *loc = colon ? colon + 1 : cn;
		size_t loc_len = (size_t)(gt - loc);
		if (loc_len == nlen && strncmp(loc, local_name, nlen) == 0) {
			size_t len = (size_t)(p - body);
			if (len >= out_sz)
				len = out_sz - 1;
			/* Unescape basic XML entities */
			size_t o = 0;
			for (size_t i = 0; i < len && o + 1 < out_sz; i++) {
				if (body[i] == '&') {
					if (strncmp(body + i, "&amp;", 5) == 0) { out[o++] = '&'; i += 4; continue; }
					if (strncmp(body + i, "&lt;", 4) == 0) { out[o++] = '<'; i += 3; continue; }
					if (strncmp(body + i, "&gt;", 4) == 0) { out[o++] = '>'; i += 3; continue; }
					if (strncmp(body + i, "&quot;", 6) == 0) { out[o++] = '"'; i += 5; continue; }
					if (strncmp(body + i, "&apos;", 6) == 0) { out[o++] = '\''; i += 5; continue; }
				}
				out[o++] = body[i];
			}
			out[o] = '\0';
			return true;
		}
		p = gt + 1;
	}
	return false;
}

static void sb_soap_start(struct sbuf *sb, const char *cwmp_id)
{
	sb_appendf(sb,
		   "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
		   "<soap:Envelope "
		   "xmlns:soap=\"http://schemas.xmlsoap.org/soap/envelope/\" "
		   "xmlns:soap-enc=\"http://schemas.xmlsoap.org/soap/encoding/\" "
		   "xmlns:xsd=\"http://www.w3.org/2001/XMLSchema\" "
		   "xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" "
		   "xmlns:cwmp=\"urn:dslforum-org:cwmp-1-0\">\n"
		   "<soap:Header>\n"
		   "<cwmp:ID soap:mustUnderstand=\"1\">");
	sb_append_xml_esc(sb, cwmp_id && cwmp_id[0] ? cwmp_id : "1");
	sb_appendf(sb, "</cwmp:ID>\n</soap:Header>\n<soap:Body>\n");
}

static void sb_soap_end(struct sbuf *sb)
{
	sb_appendf(sb, "</soap:Body>\n</soap:Envelope>\n");
}

int tr069_soap_build_inform(struct tr069_runtime *rt,
			    const struct tr069_event *events, int nevents,
			    const char *cwmp_id,
			    char *out, size_t out_cap)
{
	struct sbuf sb = { .buf = out, .cap = out_cap, .len = 0 };
	out[0] = '\0';

	tr069_dm_refresh_system(rt);

	static const char *const INFORM_BASE[] = {
		"InternetGatewayDevice.DeviceSummary",
		"InternetGatewayDevice.DeviceInfo.SpecVersion",
		"InternetGatewayDevice.DeviceInfo.HardwareVersion",
		"InternetGatewayDevice.DeviceInfo.SoftwareVersion",
		"InternetGatewayDevice.DeviceInfo.ProvisioningCode",
		"InternetGatewayDevice.ManagementServer.ConnectionRequestURL",
		"InternetGatewayDevice.ManagementServer.ParameterKey",
		"InternetGatewayDevice.WANDevice.1.WANConnectionDevice.1.WANIPConnection.1.ExternalIPAddress",
	};
	const char *extra[2];
	int nextra = 0;
	if (strcmp(rt->cfg.profile, "cu") == 0) {
		extra[nextra++] = "InternetGatewayDevice.X_CU_UserInfo.UserName";
		extra[nextra++] = "InternetGatewayDevice.X_CU_UserInfo.UserId";
	} else if (strcmp(rt->cfg.profile, "cmcc") == 0) {
		extra[nextra++] = "InternetGatewayDevice.X_CMCC_UserInfo.UserName";
		extra[nextra++] = "InternetGatewayDevice.X_CMCC_UserInfo.UserId";
	} else {
		extra[nextra++] = "InternetGatewayDevice.X_CT-COM_UserInfo.UserName";
		extra[nextra++] = "InternetGatewayDevice.X_CT-COM_UserInfo.LOID";
	}

	char iso_time[32];
	time_t now = time(NULL);
	struct tm tm;
	gmtime_r(&now, &tm);
	strftime(iso_time, sizeof(iso_time), "%Y-%m-%dT%H:%M:%SZ", &tm);

	sb_soap_start(&sb, cwmp_id);
	sb_appendf(&sb, "<cwmp:Inform>\n<DeviceId>\n");
	sb_appendf(&sb, "<Manufacturer>"); sb_append_xml_esc(&sb, rt->cfg.manufacturer); sb_appendf(&sb, "</Manufacturer>\n");
	sb_appendf(&sb, "<OUI>"); sb_append_xml_esc(&sb, rt->cfg.oui); sb_appendf(&sb, "</OUI>\n");
	sb_appendf(&sb, "<ProductClass>"); sb_append_xml_esc(&sb, rt->cfg.product_class); sb_appendf(&sb, "</ProductClass>\n");
	sb_appendf(&sb, "<SerialNumber>"); sb_append_xml_esc(&sb, rt->cfg.serial_number); sb_appendf(&sb, "</SerialNumber>\n");
	sb_appendf(&sb, "</DeviceId>\n");

	sb_appendf(&sb, "<Event soap-enc:arrayType=\"cwmp:EventStruct[%d]\">\n", nevents);
	for (int i = 0; i < nevents; i++) {
		sb_appendf(&sb, "<EventStruct><EventCode>");
		sb_append_xml_esc(&sb, events[i].code);
		sb_appendf(&sb, "</EventCode><CommandKey>");
		sb_append_xml_esc(&sb, events[i].cmd_key);
		sb_appendf(&sb, "</CommandKey></EventStruct>\n");
	}
	sb_appendf(&sb, "</Event>\n");
	sb_appendf(&sb, "<MaxEnvelopes>1</MaxEnvelopes>\n");
	sb_appendf(&sb, "<CurrentTime>%s</CurrentTime>\n", iso_time);
	sb_appendf(&sb, "<RetryCount>%u</RetryCount>\n", rt->retry_count);

	int nbase = (int)(sizeof(INFORM_BASE) / sizeof(INFORM_BASE[0]));
	sb_appendf(&sb, "<ParameterList soap-enc:arrayType=\"cwmp:ParameterValueStruct[%d]\">\n",
		   nbase + nextra);
	for (int i = 0; i < nbase + nextra; i++) {
		const char *pname = (i < nbase) ? INFORM_BASE[i] : extra[i - nbase];
		char val[256] = "";
		const char *xsd = "xsd:string";
		tr069_dm_get_param(rt, pname, val, sizeof(val), &xsd);
		sb_appendf(&sb, "<ParameterValueStruct><Name>%s</Name><Value xsi:type=\"%s\">",
			   pname, xsd);
		sb_append_xml_esc(&sb, val);
		sb_appendf(&sb, "</Value></ParameterValueStruct>\n");
	}
	sb_appendf(&sb, "</ParameterList>\n</cwmp:Inform>\n");
	sb_soap_end(&sb);
	return (int)sb.len;
}

bool tr069_soap_is_inform_response(const char *xml)
{
	return xml && xml_find_tag_open(xml, "InformResponse", NULL) != NULL;
}

struct pv_collect {
	struct sbuf *sb;
	int count;
};

static void cb_append_pv(const char *name, const char *val, const char *xsd,
			 void *ctx)
{
	struct pv_collect *c = (struct pv_collect *)ctx;
	sb_appendf(c->sb, "<ParameterValueStruct><Name>%s</Name><Value xsi:type=\"%s\">",
		   name, xsd);
	sb_append_xml_esc(c->sb, val);
	sb_appendf(c->sb, "</Value></ParameterValueStruct>\n");
	c->count++;
}

struct pn_collect {
	struct sbuf *sb;
	int count;
};

static void cb_append_pn(const char *name, bool writable, void *ctx)
{
	struct pn_collect *c = (struct pn_collect *)ctx;
	sb_appendf(c->sb,
		   "<ParameterInfoStruct><Name>%s</Name><Writable>%d</Writable></ParameterInfoStruct>\n",
		   name, writable ? 1 : 0);
	c->count++;
}

static void build_fault(struct sbuf *sb, const char *cwmp_id, int code,
			const char *msg)
{
	sb_soap_start(sb, cwmp_id);
	sb_appendf(sb,
		   "<soap:Fault>\n"
		   "<faultcode>Client</faultcode>\n"
		   "<faultstring>CWMP fault</faultstring>\n"
		   "<detail><cwmp:Fault>"
		   "<FaultCode>%d</FaultCode>"
		   "<FaultString>%s</FaultString>"
		   "</cwmp:Fault></detail>\n"
		   "</soap:Fault>\n",
		   code, msg);
	sb_soap_end(sb);
}

int tr069_soap_dispatch_acs_rpc(struct tr069_runtime *rt,
				const char *xml, size_t xml_len,
				char *resp, size_t resp_cap, size_t *resp_len)
{
	(void)xml_len;
	struct sbuf sb = { .buf = resp, .cap = resp_cap, .len = 0 };
	resp[0] = '\0';
	*resp_len = 0;

	char cwmp_id[64] = "1";
	xml_extract_text(xml, NULL, "ID", cwmp_id, sizeof(cwmp_id));

	if (xml_find_tag_open(xml, "GetRPCMethods", NULL)) {
		snprintf(rt->last_rpc, sizeof(rt->last_rpc), "GetRPCMethods");
		sb_soap_start(&sb, cwmp_id);
		sb_appendf(&sb,
			   "<cwmp:GetRPCMethodsResponse>\n"
			   "<MethodList soap-enc:arrayType=\"xsd:string[7]\">\n"
			   "<string>GetRPCMethods</string>\n"
			   "<string>GetParameterNames</string>\n"
			   "<string>GetParameterValues</string>\n"
			   "<string>SetParameterValues</string>\n"
			   "<string>AddObject</string>\n"
			   "<string>DeleteObject</string>\n"
			   "<string>Reboot</string>\n"
			   "</MethodList>\n"
			   "</cwmp:GetRPCMethodsResponse>\n");
		sb_soap_end(&sb);
		*resp_len = sb.len;
		return 0;
	}

	if (xml_find_tag_open(xml, "GetParameterValues", NULL)) {
		snprintf(rt->last_rpc, sizeof(rt->last_rpc), "GetParameterValues");
		tr069_dm_refresh_system(rt);

		char *items_buf = malloc(resp_cap);
		if (!items_buf)
			return -1;
		items_buf[0] = '\0';
		struct sbuf items = { .buf = items_buf, .cap = resp_cap, .len = 0 };
		struct pv_collect col = { .sb = &items, .count = 0 };

		const char *p = xml;
		const char *b = NULL;
		while ((p = xml_find_tag_open(p, "string", &b)) != NULL) {
			char pname[256] = "";
			if (xml_extract_text(p, NULL, "string", pname, sizeof(pname))) {
				size_t plen = strlen(pname);
				if (plen == 0 || pname[plen - 1] == '.') {
					tr069_dm_list_values(rt, pname, cb_append_pv, &col);
				} else {
					char val[256] = "";
					const char *xsd = "xsd:string";
					if (tr069_dm_get_param(rt, pname, val, sizeof(val), &xsd) == 0)
						cb_append_pv(pname, val, xsd, &col);
				}
			}
			p = b;
		}

		sb_soap_start(&sb, cwmp_id);
		sb_appendf(&sb,
			   "<cwmp:GetParameterValuesResponse>\n"
			   "<ParameterList soap-enc:arrayType=\"cwmp:ParameterValueStruct[%d]\">\n"
			   "%s"
			   "</ParameterList>\n"
			   "</cwmp:GetParameterValuesResponse>\n",
			   col.count, items_buf);
		sb_soap_end(&sb);
		free(items_buf);
		*resp_len = sb.len;
		return 0;
	}

	if (xml_find_tag_open(xml, "GetParameterNames", NULL)) {
		snprintf(rt->last_rpc, sizeof(rt->last_rpc), "GetParameterNames");
		char ppath[256] = "";
		char nlevel[16] = "0";
		xml_extract_text(xml, NULL, "ParameterPath", ppath, sizeof(ppath));
		xml_extract_text(xml, NULL, "NextLevel", nlevel, sizeof(nlevel));

		char *items_buf = malloc(resp_cap);
		if (!items_buf)
			return -1;
		items_buf[0] = '\0';
		struct sbuf items = { .buf = items_buf, .cap = resp_cap, .len = 0 };
		struct pn_collect col = { .sb = &items, .count = 0 };

		tr069_dm_list_names(rt, ppath,
				    strcmp(nlevel, "1") == 0 || strcasecmp(nlevel, "true") == 0,
				    cb_append_pn, &col);

		sb_soap_start(&sb, cwmp_id);
		sb_appendf(&sb,
			   "<cwmp:GetParameterNamesResponse>\n"
			   "<ParameterList soap-enc:arrayType=\"cwmp:ParameterInfoStruct[%d]\">\n"
			   "%s"
			   "</ParameterList>\n"
			   "</cwmp:GetParameterNamesResponse>\n",
			   col.count, items_buf);
		sb_soap_end(&sb);
		free(items_buf);
		*resp_len = sb.len;
		return 0;
	}

	if (xml_find_tag_open(xml, "SetParameterValues", NULL)) {
		snprintf(rt->last_rpc, sizeof(rt->last_rpc), "SetParameterValues");
		char pkey[64] = "";
		if (xml_extract_text(xml, NULL, "ParameterKey", pkey, sizeof(pkey)))
			snprintf(rt->cfg.parameter_key, sizeof(rt->cfg.parameter_key), "%s", pkey);

		const char *p = xml;
		const char *b = NULL;
		int set_cnt = 0;
		while ((p = xml_find_tag_open(p, "ParameterValueStruct", &b)) != NULL) {
			const char *end = strstr(b, "ParameterValueStruct>");
			char pname[256] = "", pval[256] = "";
			if (xml_extract_text(b, end, "Name", pname, sizeof(pname))) {
				xml_extract_text(b, end, "Value", pval, sizeof(pval));
				tr069_dm_set_param(rt, pname, pval);
				set_cnt++;
			}
			p = end ? end : b;
		}
		tr069_log("INFO", "SetParameterValues processed %d params (key='%s')",
			  set_cnt, rt->cfg.parameter_key);

		sb_soap_start(&sb, cwmp_id);
		sb_appendf(&sb, "<cwmp:SetParameterValuesResponse><Status>0</Status></cwmp:SetParameterValuesResponse>\n");
		sb_soap_end(&sb);
		*resp_len = sb.len;
		return 0;
	}

	if (xml_find_tag_open(xml, "AddObject", NULL)) {
		snprintf(rt->last_rpc, sizeof(rt->last_rpc), "AddObject");
		char oname[256] = "";
		xml_extract_text(xml, NULL, "ObjectName", oname, sizeof(oname));
		uint32_t inst = 0;
		if (tr069_dm_add_object(rt, oname, &inst) != 0) {
			build_fault(&sb, cwmp_id, 9004, "Resources exceeded");
		} else {
			sb_soap_start(&sb, cwmp_id);
			sb_appendf(&sb,
				   "<cwmp:AddObjectResponse>"
				   "<InstanceNumber>%u</InstanceNumber>"
				   "<Status>0</Status>"
				   "</cwmp:AddObjectResponse>\n", inst);
			sb_soap_end(&sb);
		}
		*resp_len = sb.len;
		return 0;
	}

	if (xml_find_tag_open(xml, "DeleteObject", NULL)) {
		snprintf(rt->last_rpc, sizeof(rt->last_rpc), "DeleteObject");
		char oname[256] = "";
		xml_extract_text(xml, NULL, "ObjectName", oname, sizeof(oname));
		tr069_dm_del_object(rt, oname);
		sb_soap_start(&sb, cwmp_id);
		sb_appendf(&sb, "<cwmp:DeleteObjectResponse><Status>0</Status></cwmp:DeleteObjectResponse>\n");
		sb_soap_end(&sb);
		*resp_len = sb.len;
		return 0;
	}

	if (xml_find_tag_open(xml, "SetParameterAttributes", NULL)) {
		snprintf(rt->last_rpc, sizeof(rt->last_rpc), "SetParameterAttributes");
		sb_soap_start(&sb, cwmp_id);
		sb_appendf(&sb, "<cwmp:SetParameterAttributesResponse/>\n");
		sb_soap_end(&sb);
		*resp_len = sb.len;
		return 0;
	}

	if (xml_find_tag_open(xml, "Reboot", NULL)) {
		snprintf(rt->last_rpc, sizeof(rt->last_rpc), "Reboot");
		char ckey[64] = "";
		xml_extract_text(xml, NULL, "CommandKey", ckey, sizeof(ckey));
		if (!rt->cfg.allow_reboot) {
			tr069_log("WARN", "ACS Reboot RPC rejected (allow_reboot=0, key='%s')", ckey);
			build_fault(&sb, cwmp_id, 9001, "Request denied");
		} else {
			tr069_log("INFO", "ACS Reboot RPC accepted (key='%s')", ckey);
			rt->reboot_pending = true;
			snprintf(rt->reboot_cmd_key, sizeof(rt->reboot_cmd_key), "%s", ckey);
			sb_soap_start(&sb, cwmp_id);
			sb_appendf(&sb, "<cwmp:RebootResponse/>\n");
			sb_soap_end(&sb);
		}
		*resp_len = sb.len;
		return 0;
	}

	if (xml_find_tag_open(xml, "Download", NULL)) {
		snprintf(rt->last_rpc, sizeof(rt->last_rpc), "Download(denied)");
		tr069_log("WARN", "ACS Download RPC denied for firmware safety");
		build_fault(&sb, cwmp_id, 9001, "Request denied");
		*resp_len = sb.len;
		return 0;
	}

	/* Unknown RPC: return Method not supported */
	build_fault(&sb, cwmp_id, 9000, "Method not supported");
	*resp_len = sb.len;
	return 0;
}

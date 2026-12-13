/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, Command Line Interface - Core Implementation
*/
#ifdef HAVE_CONFIG_H
#include "drv_onu_config.h"
#endif

#ifdef INCLUDE_CLI_SUPPORT

#ifdef ONU_SIMULATION
#  include <stdlib.h>		/* strtol */
#  include <stdarg.h>		/* va_start */
#  include <string.h>		/* strcpy */
#endif

#define PRE_GPE_INIT_CMD(c) #c

#include "drv_onu_api.h"
#include "ifxos_memory_alloc.h"
#include "drv_onu_event_interface.h"
#include "drv_onu_cli_core.h"

#define CLI_WARNING_TABLE_ENTRY_NOT_VALID (-2)
#define CLI_WARNING_TABLE_ENTRY_NOT_FOUND (-3)

#if defined(LINUX) && defined(__KERNEL__)
long onu_strtol(const char *cp, char **endp, unsigned int base)
{
	if (cp && cp[0] != 0 && cp[1] != 0 && cp[0] == '0' && cp[1] == 'x')
		base = 16;

	return simple_strtol(cp, endp, base);
}

/*@ #FAITHFUL-999zzzy1: use simple_strtoll like all three siblings. THREE defects in one
   four-line function, and its own siblings are the proof of the fix -- onu_strtol uses
   simple_strtol, onu_strtoul uses simple_strtoul, and onu_strtoull uses simple_strtoull,
   all with (cp, endp, base). Only this one reached for kstrtoll.
     1. `endp` WAS NEVER WRITTEN. kstrtoll has no endp parameter at all, so the caller's scan
        pointer was left exactly as it came in. In onu_cli_sscanf that means **a %lld cannot
        advance the scan**, and every conversion after it reads from the wrong position.
     2. kstrtoll's RETURN WAS IGNORED.
     3. ⇒ and therefore `res` WAS RETURNED UNINITIALISED on any parse failure -- a long long of
        stack garbage handed back to the CLI. kstrtoll leaves *res untouched when it fails.
   simple_strtoll fixes all three at once: it advances endp, and it returns 0 rather than
   garbage on a non-numeric input.
   ⚠ Availability checked, not assumed: `EXPORT_SYMBOL(simple_strtoll)` at lib/vsprintf.c:161 of
   our own linux-6.12.94 tree. It is the deprecated-but-exported family the other three already
   depend on, so this adds no new import risk. Found by a4_specs/W140. */
long long onu_strtoll(const char *cp, char **endp, unsigned int base)
{
	/*@ 🔴 #FAITHFUL-PORT(999zzzzc2 / W144 §15): STRIP THE SIGN **BEFORE** THE 0x SNIFF, AND GO
	   THROUGH OUR OWN `onu_strtoull` — the oracle's structure, and the fix for a real radix bug.
	   The old body sniffed `cp[0] == '0' && cp[1] == 'x'` at the START of the string, so a
	   LEADING MINUS defeated it: for `"-0x1F"` at base 10 the sniff failed, base stayed 10, and
	   the kernel's `simple_strtoll` recursed on `"0x1F"` at base 10 where
	   `_parse_integer_fixup_radix` does NOT strip "0x" — returning **0** with `*endp` parked at
	   `"x1F"`. The oracle @0x4e0d0 does
	       if (*str != '-') tail onu_strtoull(str, endp, base);
	       else             negate onu_strtoull(str + 1, endp, base);
	   i.e. its inner callee is its OWN `onu_strtoull`, which RE-APPLIES the 0x auto-radix to the
	   post-minus string. So stock yields **-31** where we yielded 0.
	   ⚠ REACHABLE: `onu_cli_sscanf` hardcodes base 10 for `%lld`, so any signed hex CLI argument
	     hit this. ⚠ And the three W140-filed defects on this wrapper are STALE — 999zzzy1
	     already replaced `kstrtoll` with `simple_strtoll`, so endp is written and nothing
	     uninitialised is returned; only the radix half was still wrong.
	   ⚠ The siblings `onu_strtoul`/`onu_strtoull` keep their own sniff and are UNCHANGED: they
	     are unsigned, so no sign can precede the prefix. */
	if (cp && cp[0] == '-')
		return -(long long)onu_strtoull(cp + 1, endp, base);

	return (long long)onu_strtoull(cp, endp, base);
}

unsigned long onu_strtoul(const char *cp, char **endp, unsigned int base)
{
	if (cp && cp[0] != 0 && cp[1] != 0 && cp[0] == '0' && cp[1] == 'x')
		base = 16;

	return simple_strtoul(cp, endp, base);
}

unsigned long long onu_strtoull(const char *cp, char **endp, unsigned int base)
{
	if (cp && cp[0] != 0 && cp[1] != 0 && cp[0] == '0' && cp[1] == 'x')
		base = 16;

	return simple_strtoull(cp, endp, base);
}
#endif

STATIC int32_t onu_cli_isspace(char c);
STATIC char *onu_cli_remove_whitespaces(char *str);
STATIC char *onu_cli_remove_prefix(char *str, char *prefix, int8_t length);
int onu_cli_check_help(const char *p_cmd, const char *p_usage,
		       const uint32_t bufsize_max, char *p_out);

/** 'less then' definition for binary tree, (a < b)*/
#define compLT(a,b) (strcmp(a,b) < 0)
/** 'equal' definition for binary tree, (a == b)*/
#define compEQ(a,b) (strcmp(a,b) == 0)
/** device mask */
#define CLI_MASK_DEVICE     0x0001
/** detailed information (-h) */
#define CLI_MASK_DETAILED   0x8000
/** long form of the command */
#define CLI_MASK_LONG       0x4000
/** short form of the command */
#define CLI_MASK_SHORT      0x2000

/** implementation dependend declarations */
enum cli_status {
	CLI_STATUS_OK,
	CLI_STATUS_MEM_EXHAUSTED,
	CLI_STATUS_DUPLICATE_KEY,
	CLI_STATUS_KEY_NOT_FOUND,
	CLI_STATUS_KEY_INVALID
};

/* states of the cli register process */
enum cli_register_state {
	CLI_COUNT,
	CLI_ALLOCATE,
	CLI_ACTIVE,
	CLI_DELETE
};


/** user data stored in tree */
struct cli_rec_type {
	char const *help;
	uint32_t mask;
	onu_cli_entry_t func;
};

struct cli_node_tag {
	/** left child */
	struct cli_node_tag *left;
	/** right child */
	struct cli_node_tag *right;
	/** parent */
	struct cli_node_tag *parent;
	/** key used for searching */
	char const *key;
	/** user data */
	struct cli_rec_type rec;
};

STATIC enum cli_status onu_cli_key_insert(char const *key,
					  struct cli_rec_type *rec);
STATIC enum cli_status onu_cli_key_find(char const *key,
					struct cli_rec_type *rec);
STATIC uint32_t onu_cli_tree_print(struct onu_device *p_dev,
				   const struct cli_node_tag *node,
				   const uint32_t mask);

/** root of binary tree */
STATIC struct cli_node_tag *onu_cli_root = NULL;

/* state of the cli register process */
STATIC enum cli_register_state onu_cli_register_mode = 0;
STATIC uint16_t onu_cli_nodes_number = 0;
STATIC uint16_t onu_cli_nodes_used = 0;
STATIC struct cli_node_tag *onu_cli_node_array = NULL;

/**
   allocate node for data and insert in tree
*/
STATIC enum cli_status onu_cli_key_insert(char const *key,
					  struct cli_rec_type *rec)
{
	struct cli_node_tag *x, *curr, *parent;

	if (key == NULL)
		return CLI_STATUS_KEY_INVALID;

	/* find future parent */
	curr = onu_cli_root;
	parent = NULL;
	while (curr) {
		if (compEQ(key, curr->key))
			return CLI_STATUS_DUPLICATE_KEY;
		parent = curr;
		curr = compLT(key, curr->key) ? curr->left : curr->right;
	}

	/* setup new node */
	if ((onu_cli_node_array != NULL) &&
	    (onu_cli_nodes_used < onu_cli_nodes_number) &&
	    (onu_cli_register_mode == CLI_ALLOCATE)) {
		x = (onu_cli_node_array + onu_cli_nodes_used);
		onu_cli_nodes_used++;
	} else {
		return CLI_STATUS_MEM_EXHAUSTED;
	}
	x->parent = parent;
	x->left = NULL;
	x->right = NULL;
	x->key = key;
	memcpy((void *)&x->rec, (void *)rec, sizeof(struct cli_rec_type));

	/* insert x in tree */
	if (parent)
		if (compLT(x->key, parent->key))
			parent->left = x;
		else
			parent->right = x;
	else
		onu_cli_root = x;

	return CLI_STATUS_OK;
}

/**
   find node containing data
*/
STATIC enum cli_status onu_cli_key_find(char const *key,
					struct cli_rec_type *rec)
{
	struct cli_node_tag *curr = onu_cli_root;

	while (curr != NULL) {
		if (compEQ(key, curr->key)) {
			memcpy((void *)rec, (void *)&curr->rec,
			       sizeof(struct cli_rec_type));
			return CLI_STATUS_OK;
		} else {
			curr =
			    compLT(key, curr->key) ? curr->left : curr->right;
		}
	}
	return CLI_STATUS_KEY_NOT_FOUND;
}

/**
   print binary tree
*/
STATIC uint32_t onu_cli_tree_print(struct onu_device *p_dev,
				   const struct cli_node_tag *node,
				   const uint32_t mask)
{
	int32_t ret;

	if (node == NULL)
		return 0;

	onu_cli_tree_print(p_dev, node->left, mask);

	if ((p_dev->help_out_len + 64) >= p_dev->help_max_len)
		return 0;

	if ((node->rec.mask & mask)
	    && ((node->rec.mask & CLI_MASK_LONG) == (mask & CLI_MASK_LONG))) {
		if ((mask & CLI_MASK_DETAILED) == CLI_MASK_DETAILED) {
			if (node->rec.func) {
				ret =
				    node->rec.func(p_dev, "-h",
						   p_dev->help_max_len -
						   p_dev->help_out_len,
						   p_dev->help_out);
				if (ret < 0)
					ret = 0;
				p_dev->help_out_len += ret;
				p_dev->help_out += ret;
			}
		} else {
			/*@ #FAITHFUL-999zzzzgs — the MIRROR of 999zzzzzzzzzzd0 in the
			   optic module, and the two vendor CLI cores are the same source:
			   the oracle's body here is register-for-register identical to
			   optic_cli_tree_print's ($21 = the format, $19 = " ", $23 = "%s",
			   $20 = "n/a", $22 = "-h" — same allocation, same order).
			     14ad4  lw    $7,0xc($16)          a3 = node->key
			     14ad8  addiu $6,$20,%lo($LC0)     a2 = "n/a"
			     14adc  movn  $6,$5,$8             a2 = help when strcmp differs
			     14ae0  jal   sprintf
			     14ae4    move $5,$21              DELAY SLOT: '%-12s %s\n'
			   ⇒ column TWELVE and an always-present separating space, where our
			   pad loop used ten and emitted NOTHING once the help reached ten
			   characters.  The oracle's ANON body sits after
			   onu_cli_autogen_register+0x2228, which is why string_attrib
			   reports no referrer for this format.
			   ⚠ As in the optic twin, the oracle ALSO sprintf's the help alone
			   just before this into the SAME unadvanced pointer, so that write is
			   overwritten and has no observable; not reproduced. */
			ret = sprintf(p_dev->help_out, "%-12s %s" ONU_CRLF,
				      strcmp(node->rec.help, CLI_EMPTY_CMD) != 0
					      ? node->rec.help
					      : CLI_EMPTY_CMD_HELP,
				      node->key);
			if (ret < 0)
				ret = 0;
			p_dev->help_out_len += ret;
			p_dev->help_out += ret;
		}
	}

	return onu_cli_tree_print(p_dev, node->right, mask);
}

/** Handle command

   \param[in] p_dev      Device Context Pointer
   \param[in] commands Input commands
   \param[in] out      Output FD
*/
int onu_cli_help(struct onu_device *p_dev,
			const char *commands,
			const uint32_t max_buf_size, char *out)
{
	int ret = 0;
	uint32_t mask = CLI_MASK_DEVICE | CLI_MASK_LONG;

	/*enum onu_errorcode fct_ret = (enum onu_errorcode) 0; */

#ifndef ONU_DEBUG_DISABLE
	static const char USAGE[] =
	    "Long Form: Help" ONU_CRLF "Short Form: help" ONU_CRLF
	    ONU_CRLF
	    "Input Parameter" ONU_CRLF
	    ONU_CRLF
	    "Output Parameter" ONU_CRLF
	    "- enum onu_errorcode errorcode" ONU_CRLF ONU_CRLF;
#else
#undef USAGE
#define USAGE ""
#endif

	if ((ret = onu_cli_check_help(commands, USAGE, max_buf_size, out)) >= 0)
		return ret;

	if (strlen(commands)) {
		if (strcmp(commands, "detailed") == 0)
			mask |= CLI_MASK_DETAILED;
		else
			return sprintf(out, "errorcode=-1 (unknown sub command)"
					    ONU_CRLF);
	}

	p_dev->help_out = out;
	p_dev->help_out_len = 0;
	p_dev->help_max_len = max_buf_size;

	onu_cli_tree_print(p_dev, onu_cli_root, mask);
	out[p_dev->help_out_len] = 0;
	return p_dev->help_out_len + 1;
}

/**
   For a detailed description of the function, its arguments and return value
   please refer to the description in the header file 'drv_onu_cli_core.h'
*/
int onu_cli_init(void)
{
	if (onu_cli_node_array != NULL) {
		ONU_DEBUG_WRN("CLI_Init already done.");
		return -1;
	}

	onu_cli_nodes_used = 0;
	/* count necessary number of nodes */
	onu_cli_nodes_number = 0;
	onu_cli_register_mode = CLI_COUNT;
	onu_cli_misc_register();
	onu_cli_autogen_register();

	if (onu_cli_nodes_number == 0) {
		ONU_DEBUG_ERR("command list empty");
		return -1;
	}

	ONU_DEBUG_MSG("allocate memory for %d nodes", onu_cli_nodes_number);

	onu_cli_node_array =
	    IFXOS_MemAlloc(onu_cli_nodes_number * sizeof(struct cli_node_tag));
	if (onu_cli_node_array == NULL) {
		ONU_DEBUG_ERR("memory allocation error");
		return -1;
	}
	memset(onu_cli_node_array, 0,
	       onu_cli_nodes_number * sizeof(struct cli_node_tag));

	onu_cli_register_mode = CLI_ALLOCATE;
	onu_cli_misc_register();
	onu_cli_autogen_register();
	onu_cli_register_mode = CLI_ACTIVE;

	ONU_DEBUG_MSG("%d commands registered", onu_cli_nodes_used);

	return 0;
}

/**
   Detect spaces.
*/
STATIC int32_t onu_cli_isspace(char c)
{
	if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
		return 1;
	return 0;
}

/**
   Remove leading, tailing and double whitespaces
   Arguments has to have only one space in between to get sure that the CLI
   comments are working correctly.
*/
STATIC char *onu_cli_remove_whitespaces(char *str)
{
	char *buf;
	char *rd, *wr;
	int32_t i = 0;

	/* remove leading whitespaces */
	for (buf = str; buf && *buf && onu_cli_isspace(*buf); ++buf) {
		;
	}

	/* remove double spaces in between and at the end */
	rd = buf;
	wr = buf;
	for (i = 0; wr && rd && *rd != '\0'; ++rd) {
		if (onu_cli_isspace(*rd)) {
			if ((i == 0) && (*(rd + 1) != '\0')) {
				*wr = *rd;
				wr++;
				i++;
			}
		} else {
			i = 0;
			*wr = *rd;
			wr++;
		}
	}

	/* Write string termination */
	if (wr && (wr != rd))
		*wr = '\0';

	return buf;
}

/**
   Remove leading, tailing and double whitespaces
   Arguments has to have only one space in between to get sure that the CLI
   comments are working correctly.
*/
STATIC char *onu_cli_remove_prefix(char *str, char *prefix, int8_t length)
{
	char *buf;
	char *rd, *wr;
	int32_t i = 0;
	uint8_t l = 0;

	buf = str;

	/* remove prefix at front */
	for (rd = buf, wr = buf; wr && rd && *rd != '\0';
	     ++rd) {
		if (l < length) {
			/* prefix check */
			if (*rd == prefix[l]) {
				l++;
			} else {
				for (i = 0; i < l; i++) {
					*wr = prefix[i];
					wr++;
				}
				l = length;

				*wr = *rd;
				wr++;
			}
		} else {
			*wr = *rd;
			wr++;
		}
	}

	/* Write string termination */
	if (wr && (wr != rd))
		*wr = '\0';

	return buf;
}

/**
   Check whether given CLI command (with full or short name passed via `cmd`,
   and handler passed via `f`) is allowed to be executed. All commands are
   allowed after GPE init, only a subset of
   commands - \ref PRE_GPE_INIT_COMMANDS - is allowed prior to GPE init.
*/
STATIC bool is_cli_allowed(struct onu_device *p_dev, char *cmd, void *f)
{
	static const char *preinit_cmds[] = { PRE_GPE_INIT_COMMANDS };
	struct cli_rec_type rec = { NULL, 0, NULL };
	unsigned int i;

	if (((struct onu_control*)p_dev->ctrl)->gpe_init == false) {
		for (i = 0; i < ARRAY_SIZE(preinit_cmds); i++) {
			if (strcmp(preinit_cmds[i], cmd) == 0) {
				return true;
			} else {
				/* we may be called via short form, check
				 * it here */
				if (onu_cli_key_find(preinit_cmds[i], &rec) !=
				    CLI_STATUS_OK)
					return false;

				if (f == rec.func)
					return true;
			}
		}

		/*@ #FAITHFUL-999zzzzw4 (W389 §4): after the list, 7.5.1 still admits `help' (strcmp with $LC11
		   @0x1519c). CLI gate only — the ioctl gate has no such arm. */
		return strcmp(cmd, "help") == 0;
	} else {
		return true;
	}
}

/**
   For a detailed description of the function, its arguments and return value
   please refer to the description in the header file 'drv_cli_cli.h'
*/
int onu_cli_command_execute(struct onu_device *dev_ctx, char *buffer,
			    const uint32_t max_buffer_size)
{
	struct cli_rec_type rec = { NULL, 0, NULL };
	char *cmd = NULL;
	char *arg = NULL;

	if (buffer == NULL)
		return -1;

	buffer = onu_cli_remove_whitespaces(buffer);
	buffer = onu_cli_remove_prefix(buffer, "CLI_", 3);

	cmd = buffer;
	arg = buffer;

	/* strip the command word */
	while (*arg) {
		if (onu_cli_isspace(*arg)) {
			*arg = 0;
			arg++;
			break;
		}
		arg++;
	}

	switch (onu_cli_key_find(cmd, &rec)) {
	case CLI_STATUS_OK:
		/*@ #FAITHFUL-999zzzzw4 (W389 §4): all three replies end in "\n" in 7.5.1 ($LC14 / $LC12 / $LC13 @str+0x6da4 /
		   0x6d50 / 0x6d84) — a literal "\n", not ONU_CRLF, which can be "\r\n". */
		if (!is_cli_allowed(dev_ctx, cmd, rec.func))
			return sprintf(buffer, "errorcode=%d\n",
				       ONU_STATUS_GPE_NOT_INITIALIZED);

		if (rec.func != NULL)
			return rec.func(dev_ctx, arg, max_buffer_size, buffer);
		else
			return sprintf(buffer,
				       "errorcode=-1 (internal error, "
				       "no function pointer)\n");

		break;

	default:
		return sprintf(buffer, "errorcode=-1 (unknown command)\n");
	}

	return 0;
}

/**
   For a detailed description of the function, its arguments and return value
   please refer to the description in the header file 'drv_cli_cli.h'
*/
int onu_cli_command_add(char const *short_name, char const *long_name,
			onu_cli_entry_t cliEntry)
{
	struct cli_rec_type rec;

	if (onu_cli_register_mode == CLI_COUNT) {
		onu_cli_nodes_number += 2;
		return 0;
	}
	if (onu_cli_register_mode != CLI_ALLOCATE)
		return -1;

	rec.mask = 0;

	if (short_name == NULL) {
		ONU_DEBUG_ERR("short_name pointer is invalid");
		return -1;
	}

	if (long_name == NULL) {
		ONU_DEBUG_ERR("long_name pointer is invalid");
		return -1;
	}

	rec.func = cliEntry;
	rec.mask |= CLI_MASK_DEVICE;
	rec.help = long_name;

	switch (onu_cli_key_insert(short_name, &rec)) {
	case CLI_STATUS_KEY_INVALID:
		ONU_DEBUG_ERR("invalid key %s for %s", short_name, rec.help);
		return -1;

	case CLI_STATUS_DUPLICATE_KEY:
		ONU_DEBUG_WRN("duplicate key %s for %s", short_name, rec.help);
		/* this is non fatal error ;-)
		   return -1; */
		break;

	case CLI_STATUS_MEM_EXHAUSTED:
		ONU_DEBUG_ERR("memory allocation error");
		return -1;

	case CLI_STATUS_OK:
		break;

	default:
		ONU_DEBUG_ERR("insert key aborted");
		return -1;
	}

	rec.mask |= CLI_MASK_LONG;
	rec.help = short_name;

	switch (onu_cli_key_insert(long_name, &rec)) {
	case CLI_STATUS_KEY_INVALID:
		ONU_DEBUG_ERR("invalid key %s for %s", long_name, rec.help);
		return -1;

	case CLI_STATUS_DUPLICATE_KEY:
		ONU_DEBUG_ERR("duplicate key %s for %s", long_name, rec.help);
		return -1;

	case CLI_STATUS_MEM_EXHAUSTED:
		ONU_DEBUG_ERR("memory allocation error");
		return -1;

	case CLI_STATUS_OK:
		break;

	default:
		ONU_DEBUG_ERR("insert key aborted");
		return -1;
	}

	return 0;
}

/*
   For a detailed description of the function, its arguments and return value
   please refer to the description in the header file 'drv_cli_cli.h'
*/
int onu_cli_shutdown(void)
{
	struct cli_node_tag *tmp_root = onu_cli_node_array;

	onu_cli_register_mode = CLI_DELETE;

	/* set to NULL to disable future executions */
	onu_cli_root = NULL;
	onu_cli_node_array = NULL;

	IFXOS_MemFree(tmp_root);

	onu_cli_register_mode = CLI_COUNT;

	return 0;
}

/*@ #FAITHFUL-DEVIATION(cli %s token bound) — DEVIATIONS §A (W400 ONU-14, the A25 class): onu_cli_sscanf's 's'
   arm copies a token of any length (it stops only at ' ', '\t', '\n', '\r' or the end), in the oracle too. A
   wrapper that parses "%s" into a fixed array asks this first: false when ANY whitespace-free run of the command
   reaches `size`, i.e. when the copy plus its NUL could not fit. Measuring the longest run rather than "the n-th
   token" keeps it right whatever the preceding %u conversions consume. */
bool onu_cli_str_token_fits(const char *p_cmd, const size_t size)
{
	size_t run = 0;

	for (; *p_cmd; p_cmd++) {
		if ((*p_cmd == ' ') || (*p_cmd == '\t') || (*p_cmd == '\n') || (*p_cmd == '\r'))
			run = 0;
		else if (++run >= size)
			return false;
	}
	return true;
}

/**
   sscanf implementation with uint8 support.
*/
int32_t onu_cli_sscanf(const char *buf, char const *fmt, ...)
{
#ifndef _lint
	va_list marker;
#endif
	char const *p, *a;
	char *r = 0;
	const char *s = buf;
	int ret = 0, mode = 32, base = 10, array = 0, i;
	int *v32 = 0;
	long long *v64 = 0;
	short *v16 = 0;
	char *v8 = 0;
	unsigned int *vu32 = 0;
	uint64_t *vu64 = 0;
	unsigned short *vu16 = 0;
	unsigned char *vu8 = 0;

#ifndef _lint
	va_start(marker, fmt);
#endif

	if (s == NULL)
		goto SF_END;

	for (p = fmt; *p; p++) {
		if (*p != '%')
			continue;

		if (s == NULL)
			goto SF_END;

		/* skip spaces and tabs */
		while ((*s == ' ') || (*s == '\t'))
			s++;

		if (s == 0 || *s == 0)
			goto SF_END;

		switch (*++p) {
		case 0:
			/* ret = 0; */
			goto SF_END;

			/* 8 bit */
		case 'b':
			mode = 8;
			p++;
			break;

			/* 16 bit */
		case 'h':
			mode = 16;
			p++;
			break;

			/* 32 bit */
		case 'l':
			mode = 32;
			p++;
			if (*p == 'l') {
				/* 64 bit */
				mode = 64;
				p++;
			}
			break;

			/* 32 bit */
		default:
			mode = 32;
			break;
		}

		/*@ #FAITHFUL-999zzzzw4 (W389 §6): base 0 for d/i/u (`move $23,$zero' @0x155cc/0x155e4), so a leading 0 is
		   octal and 0x/0X is hex exactly as stock parses them ("010" = 8, "0X1F" = 31, "-0x10" = -16). */
		switch (*p) {
		case 'd':
		case 'i':
		case 'u':
			base = 0;
			break;

		case 'x':
			base = 16;
			break;

		default:
			break;
		}

		a = p + 1;
		i = 0;

		array = 1;

		switch (*a) {
		case '[':
			a++;
			if (*a) {
				/*@ #FAITHFUL-999zzzzw4: a SIGNED char (`seb' @0x15620); plain char is unsigned under 6.12's
				   -funsigned-char, so ours kept counts 128..255 that stock turns negative. */
				array = (signed char)onu_strtol(a, NULL, 10);
				if (array > 256) {
					array = 0;
				}
				do {
					a++;
					if (*a == ']') {
						a++;
						break;
					}
				} while (*a);
			}
			break;

		default:
			break;
		}

		switch (*p) {
		case 0:
			/* ret = 0; */
			goto SF_END;

			/* string */
		case 's':
			{
#ifndef _lint
				r = va_arg(marker, char *);
#endif
				if (r != NULL) {
					const char *q = s;
					do {
						if ((*q == ' ') || (*q == '\t'))
							q++;
						else
							break;
					} while (*q);
					if (*q) {
						do {
							if ((*q != ' ')
							    && (*q != '\t')
							    && (*q != '\n')
							    && (*q != '\r'))
								*r++ = *q++;
							else
								break;
						} while (*q);
						s = q;
						*r = 0;
						ret++;
					}
				}
				break;
			}

			/* signed */
		case 'd':
		case 'i':
			{
				switch (mode) {
				case 8:
#ifndef _lint
					v8 = va_arg(marker, char *);
#endif
					if (v8 != NULL) {
						for (i = 0; i < array; i++) {
							if (s && *s != 0) {
								char *ptr =
								    NULL;
								v8[i] =
								    (char)
								    onu_strtol
								    (s, &ptr,
								     base);
								if (ptr) {
									while ((*ptr == ' ') || (*ptr == '\t') || (*ptr == '\n') || (*ptr == '\r'))
										ptr++;
								}
								s = ptr;
								ret++;
							} else {
								break;
							}
						}
					}
					break;

				case 16:
#ifndef _lint
					v16 = va_arg(marker, short *);
#endif
					if (v16 != NULL) {
						for (i = 0; i < array; i++) {
							if (s && *s != 0) {
								char *ptr =
								    NULL;
								v16[i] =
								    (short)
								    onu_strtol
								    (s, &ptr,
								     base);
								if (ptr) {
									while ((*ptr == ' ') || (*ptr == '\t') || (*ptr == '\n') || (*ptr == '\r'))
										ptr++;
								}
								s = ptr;
								ret++;
							} else {
								break;
							}
						}
					}
					break;

				case 32:
#ifndef _lint
					v32 = va_arg(marker, int *);
#endif
					if (v32 != NULL) {
						for (i = 0; i < array; i++) {
							if (s && *s != 0) {
								char *ptr =
								    NULL;
								v32[i] =
								    (int)
								    onu_strtol
								    (s, &ptr,
								     base);
								if (ptr) {
									while ((*ptr == ' ') || (*ptr == '\t') || (*ptr == '\n') || (*ptr == '\r'))
										ptr++;
								}
								s = ptr;
								ret++;
							} else {
								break;
							}
						}
					}
					break;

				case 64:
#ifndef _lint
					v64 = va_arg(marker, long long *);
#endif
					if (v64 != NULL) {
						for (i = 0; i < array; i++) {
							if (s && *s != 0) {
								char *ptr =
								    NULL;
								v64[i] =
								    (long long)
								    onu_strtoll(s, &ptr, base);
								if (ptr) {
									while ((*ptr == ' ') || (*ptr == '\t') || (*ptr == '\n') || (*ptr == '\r'))
										ptr++;
								}
								s = ptr;
								ret++;
							} else {
								break;
							}
						}
					}
					break;
				default:
					break;
				}
				break;
			}

			/* unsigned */
		case 'u':
			/* hexadecimal */
		case 'x':
			{
				switch (mode) {
				case 8:
#ifndef _lint
					vu8 = va_arg(marker, unsigned char *);
#endif
					if (vu8 != NULL) {
						for (i = 0; i < array; i++) {
							if (s && *s != 0) {
								char *ptr =
								    NULL;
								vu8[i] =
								    (unsigned
								     char)
								    onu_strtoul
								    (s, &ptr,
								     base);
								if (ptr) {
									while ((*ptr == ' ') || (*ptr == '\t') || (*ptr == '\n') || (*ptr == '\r'))
										ptr++;
								}
								s = ptr;
								ret++;
							} else {
								break;
							}
						}
					}
					break;

				case 16:
#ifndef _lint
					vu16 = va_arg(marker, unsigned short *);
#endif
					if (vu16 != NULL) {
						for (i = 0; i < array; i++) {
							if (s && *s != 0) {
								char *ptr =
								    NULL;
								vu16[i] =
								    (unsigned
								     short)
								    onu_strtoul
								    (s, &ptr,
								     base);
								if (ptr) {
									while ((*ptr == ' ') || (*ptr == '\t') || (*ptr == '\n') || (*ptr == '\r'))
										ptr++;
								}
								s = ptr;
								ret++;
							} else {
								break;
							}
						}
					}
					break;

				case 32:
#ifndef _lint
					vu32 = va_arg(marker, unsigned int *);
#endif
					if (vu32 != NULL) {
						for (i = 0; i < array; i++) {
							if (s && *s != 0) {
								char *ptr =
								    NULL;
								vu32[i] =
								    (unsigned
								     int)
								    onu_strtoul
								    (s, &ptr,
								     base);
								if (ptr) {
									while ((*ptr == ' ') || (*ptr == '\t') || (*ptr == '\n') || (*ptr == '\r'))
										ptr++;
								}
								s = ptr;
								ret++;
							} else {
								break;
							}
						}
					}
					break;

				case 64:
#ifndef _lint
					vu64 = va_arg(marker, uint64_t *);
#endif
					if (vu64 != NULL) {
						for (i = 0; i < array; i++) {
							if (s && *s != 0) {
								char *ptr =
								    NULL;
								vu64[i] =
								    (uint64_t)
								    onu_strtoull
								    (s, &ptr,
								     base);
								if (ptr) {
									while ((*ptr == ' ') || (*ptr == '\t') || (*ptr == '\n') || (*ptr == '\r'))
										ptr++;
								}
								s = ptr;
								ret++;
							} else {
								break;
							}
						}
					}
					break;

				default:
					break;
				}
				break;

			}
		default:
			break;
		}

		if (a != (p + 1)) {
			p = a;
		}
		if (!*p)
			break;
	}

SF_END:

#ifndef _lint
	va_end(marker);
#endif

	return ret;
}

int onu_cli_check_help(const char *p_cmd, const char *p_usage,
		       const uint32_t bufsize_max, char *p_out)
{
	if (p_cmd && (strstr(p_cmd, "-h") || strstr(p_cmd, "--help")
		      || strstr(p_cmd, "/h") || strstr(p_cmd, "-?"))) {
		if (strlen(p_usage) < bufsize_max)
			return sprintf(p_out, "%s", p_usage);
		else
			return 0;
	}
	return -1;
}

#endif				/* INCLUDE_CLI_SUPPORT */

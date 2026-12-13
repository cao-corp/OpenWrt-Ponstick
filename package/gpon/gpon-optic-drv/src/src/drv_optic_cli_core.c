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
#include "drv_optic_config.h"
#endif

#ifdef INCLUDE_CLI_SUPPORT
#include "drv_optic_common.h"

#ifdef OPTIC_SIMULATION
#  include <stdlib.h>           /* strtol */
#  include <stdarg.h>           /* va_start */
#  include <string.h>           /* strcpy */
#endif

#include "drv_optic_api.h"

#include "ifxos_memory_alloc.h"

#include "drv_optic_cli_core.h"


#define CLI_WARNING_TABLE_ENTRY_NOT_VALID (-2)
#define CLI_WARNING_TABLE_ENTRY_NOT_FOUND (-3)

#if defined(LINUX) && defined(__KERNEL__)
/*@ #OPTIC-STATIC(999zzzzzzzzzzb4): functions marked `static` here had no prototype
   anywhere (GCC 15 -Wmissing-prototypes) and are referenced from exactly ONE
   translation unit -- every apparent cross-file reference was a COMMENT. The oracle
   binds them LOCAL or has no symbol at all, so static moves us toward 7.5.1. */
static long optic_strtol ( const char *cp, char **endp, unsigned int base)
{
	if (cp && cp[0] != 0 && cp[1] != 0 && cp[0] == '0' && cp[1] == 'x')
		base = 16;

	return simple_strtol(cp, endp, base);
}

/*@ #OPTIC-STATIC(999zzzzzzzzzzb4), CLOSED by 999zzzzzzzzzzf3.  The comment here used to say
   __maybe_unused was carrying the evidence of a MISSING CALL SITE: 7.5.1's optic_strtoul is
   LOCAL, 48 B @0x23bbc, with exactly 2 callers.  Both of those callers are inside the
   `goidea` handler @0x23934 and @0x239d8, which this patch ports as cli_goi_dbg_event_add
   below -- so the count is now 2 on both sides and the marker is retired rather than
   restated.  Kept static: the oracle binds it LOCAL and its only callers are in this file. */
static unsigned long optic_strtoul ( const char *cp, char ** endp, unsigned int base )
{
	if (cp && cp[0] != 0 && cp[1] != 0 && cp[0] == '0' && cp[1] == 'x')
		base = 16;

	return simple_strtoul(cp, endp, base);
}
#else
#include "ifxos_std_defs.h"
   #define optic_strtol strtol
   #define optic_strtoul strtoul
#endif

STATIC int32_t optic_cli_isspace ( char c );
STATIC char *optic_cli_remove_whitespaces ( char *str );
STATIC char *optic_cli_remove_prefix( char *str, char *prefix,
				      int8_t length );
int optic_cli_check_help ( const char *p_cmd, const char *p_usage,
			   const uint32_t bufsize_max, char *p_out );

/** 'less then' defintion for binary tree, (a < b)*/
#define comp_lt(a,b) (strcmp(a,b) < 0)
/** 'equal' defintion for binary tree, (a == b)*/
#define comp_eq(a,b) (strcmp(a,b) == 0)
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
enum cli_registerstate {
	CLI_COUNT,
	CLI_ALLOCATE,
	CLI_ACTIVE,
	CLI_DELETE
};

/** user data stored in tree */
struct cli_rectype {
	char const *help;
	uint32_t mask;
	optic_cli_entry func;
};

struct cli_node {
	/** left child */
	struct cli_node *left;
	/** right child */
	struct cli_node *right;
	/** parent */
	struct cli_node *parent;
	/** key used for searching */
	char const *key;
	/** user data */
	struct cli_rectype rec;
};

STATIC enum cli_status optic_cli_key_insert ( char const *key,
					      struct cli_rectype *rec) ;
STATIC enum cli_status optic_cli_key_find ( char const *key,
					    struct cli_rectype *rec );
STATIC uint32_t optic_cli_tree_print ( struct optic_device *p_dev,
				       const struct cli_node *node,
				       const uint32_t mask );

/** root of binary tree */
STATIC struct cli_node *optic_cli_root = NULL;

/* state of the cli register process */
STATIC enum cli_registerstate optic_cli_register_mode = 0;
STATIC uint16_t optic_cli_nodes_number = 0;
STATIC uint16_t optic_cli_nodes_used = 0;
STATIC struct cli_node *optic_cli_node_array = NULL;

/**
   allocate node for data and insert in tree
*/
STATIC enum cli_status optic_cli_key_insert ( char const *key,
					      struct cli_rectype *rec )
{
	struct cli_node *x, *curr, *parent;

	if (key == NULL)
		return CLI_STATUS_KEY_INVALID;

	/* find future parent */
	curr = optic_cli_root;
	parent = NULL;
	while (curr) {
		if (comp_eq(key, curr->key))
			return CLI_STATUS_DUPLICATE_KEY;
		parent = curr;
		curr = comp_lt(key, curr->key) ? curr->left : curr->right;
	}

	/* setup new node */
	if ((optic_cli_node_array != NULL) &&
	    (optic_cli_nodes_used < optic_cli_nodes_number) &&
	    (optic_cli_register_mode == CLI_ALLOCATE)) {
		x = (optic_cli_node_array + optic_cli_nodes_used);
		optic_cli_nodes_used++;
	} else {
		return CLI_STATUS_MEM_EXHAUSTED;
	}
	x->parent = parent;
	x->left = NULL;
	x->right = NULL;
	x->key = key;
	memcpy((void *)&x->rec, (void *)rec, sizeof(struct cli_rectype));

	/* insert x in tree */
	if (parent)
		if (comp_lt(x->key, parent->key))
			parent->left = x;
		else
			parent->right = x;
	else
		optic_cli_root = x;

	return CLI_STATUS_OK;
}

/**
   find node containing data
*/
STATIC enum cli_status optic_cli_key_find ( char const *key,
					    struct cli_rectype *rec )
{
	struct cli_node *curr = optic_cli_root;

	while (curr != NULL) {
		if (comp_eq(key, curr->key)) {
			memcpy((void *)rec, (void *)&curr->rec,
				sizeof(struct cli_rectype));
			return CLI_STATUS_OK;
		} else {
 			curr = comp_lt(key, curr->key) ?
 				curr->left : curr->right;
		}
	}
	return CLI_STATUS_KEY_NOT_FOUND;
}

/**
   print binary tree
*/
STATIC uint32_t optic_cli_tree_print ( struct optic_device *p_dev,
				       const struct cli_node *node,
				       const uint32_t mask )
{
	int32_t ret;

	if (node == NULL)
		return 0;

	optic_cli_tree_print (p_dev, node->left, mask);

	if ((p_dev->help_out_len + 64) >= p_dev->help_max_len)
		return 0;

	if ((node->rec.mask & mask) &&
	    ((node->rec.mask & CLI_MASK_LONG) == (mask & CLI_MASK_LONG))) {
		if ((mask & CLI_MASK_DETAILED) == CLI_MASK_DETAILED) {
			if (node->rec.func) {
				ret = node->rec.func(p_dev, "-h",
 					p_dev->help_max_len -
 					p_dev->help_out_len, 
					p_dev->help_out);
				if (ret < 0)
					ret = 0;
				p_dev->help_out_len += ret;
				p_dev->help_out += ret;
			}
		} else {
			/*@ #FAITHFUL-999zzzzzzzzzzd0 oracle @0x23fcc-0x23fdc — ONE
			   sprintf with a WIDTH SPECIFIER, not a hand-rolled pad loop:
			     23fcc  lw    $7,0xc($16)        a3 = node->key
			     23fd0  addiu $6,$20,%lo($LC0)   a2 = "n/a"
			     23fd4  movn  $6,$5,$8           a2 = help when strcmp != 0
			     23fd8  jal   sprintf
			     23fdc    move $5,$21            DELAY SLOT: a1 = '%-12s %s\n'
			   ⇒ TWO output differences, both visible in `optic help':
			     · the column is 12, not our 10;
			     · `%-12s ' always emits at least ONE separating space, where our
			       pad loop emitted NONE once the help text reached 10 characters,
			       so a long help ran straight into its key.
			   ⚠ NOT REPRODUCED, and stated rather than silently dropped: the oracle
			   ALSO sprintf's the help text on its own immediately before this, at
			   @0x23f7c ("n/a") or @0x23f90 ("%s"), into the SAME `help_out' pointer
			   without advancing it — so that write is overwritten by this one and has
			   no observable. Reproducing a dead store would add a wasted write and
			   change nothing. */
			ret = sprintf(p_dev->help_out, "%-12s %s" OPTIC_CRLF,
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

	return optic_cli_tree_print (p_dev, node->right, mask);
}

/** Handle command

   \param[in] p_dev     Device Context Pointer
   \param[in] pcmds     Input commands
   \param[in] p_out     Output FD
*/
/*@ #FAITHFUL-999zzzzzzzzzzf5 (W270, task #362): NOT static any more.  7.5.1 registers `help' from
   optic_cli_misc_register @0x23a2c, and the handler argument of that call is a NAMED
   relocation -- `lui $6, R_MIPS_HI16 optic_cli_help' @0x23a34 with its LO16 in the delay
   slot @0x23a4c -- while the seven other handlers that function registers are `.text'
   plus an addend.  A named relocation means the symbol was undefined in that translation
   unit at assembly time, i.e. cross-TU; a section-relative one means same-TU.  So in
   7.5.1 this handler is visible outside drv_optic_cli_core.c and the registration lives
   in the misc list, which is what this patch restores. */
int optic_cli_help ( struct optic_device *p_dev,
			    const char *p_cmds,
			    const uint32_t bufsize_max,
			    char *p_out)
{
	int ret = 0;
	uint32_t mask = CLI_MASK_DEVICE | CLI_MASK_LONG;

	/*enum optic_errorcode fct_ret = (enum optic_errorcode) 0; */

#ifndef OPTIC_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: Help" OPTIC_CRLF
		"Short Form: help" OPTIC_CRLF
		OPTIC_CRLF
		"Input Parameter" OPTIC_CRLF
		OPTIC_CRLF
		"Output Parameter" OPTIC_CRLF
		"- enum optic_errorcode errorcode" OPTIC_CRLF OPTIC_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = optic_cli_check_help ( p_cmds, usage, bufsize_max, p_out ))
	    >= 0) {
		return ret;
   	}

	if (strlen(p_cmds)) {
		if (strcmp(p_cmds, "detailed") == 0) {
			mask |= CLI_MASK_DETAILED;
		} else {
			/*@ #FAITHFUL-999zzzzzzzzzzc9 oracle optic_cli_help @0x24ff4:
			   `sprintf($18, $LC25)' as a TAIL CALL (`j sprintf' @0x24ffc),
			   and $LC25 is the WHOLE reply -- 'unknown sub command' plus a
			   newline, with NO errorcode prefix. Ours invented one. */
			return sprintf ( p_out,
			   "unknown sub command" OPTIC_CRLF );
		}
	}

	p_dev->help_out = p_out;
	p_dev->help_out_len = 0;
	p_dev->help_max_len = bufsize_max;

	optic_cli_tree_print (p_dev, optic_cli_root, mask);
	p_out[p_dev->help_out_len] = 0;
	return p_dev->help_out_len + 1;
}


/*@ #FAITHFUL-999zzzzzzzzzzf5: cross-TU for the same measured reason as optic_cli_help above --
   `R_MIPS_HI16 optic_cli_version_info_get' @0x23a58 inside optic_cli_misc_register. */
int optic_cli_version_info_get ( struct optic_device *p_dev,
	                                const char *p_cmd,
	                                const uint32_t bufsize_max,
	                                char *p_out )
{
	(void) p_dev;
	(void) p_cmd;
	(void) bufsize_max;

	return sprintf(p_out,
	               "errorcode=%d version=\"%s\" type=\"%s\" " OPTIC_CRLF,
	               (int)OPTIC_STATUS_OK, OPTIC_VER_STR, GPON_OPTIC_TYPE);
}

/*@* #FAITHFUL-999zzzzzzzzzzf3 -- 7.5.1 CLI verb `goidea`, oracle handler @0x23880 (428 B),
   registered LAST by optic_cli_misc_register @0x23b30 as ("goidea", "goi_dbg_event_add").
   There is NO `goi_dbg_event_add` function on either side: the handler injects a synthetic
   record straight into the optic event FIFO via optic_fifo_write @0x23990, with the same
   (&p_ctrl->event_worker, &p_ctrl->fifo_worker) pair optic_alarm uses (`addiu $4,$18,0x18`
   and `addiu $5,$18,0x68` @0x13334, and identically @0x23988/@0x23984 here).

   THE PARSE, read off the emission rather than assumed:
     - The command line is copied into p_out first (byte loop @0x238e4-0x238fc, bounded by
       bufsize_max) because strsep TOKENISES IN PLACE and p_cmd is const.  When bufsize_max
       is 0 the copy is skipped entirely (`beqz $20` @0x238d4) and the parse runs over
       whatever p_out already held -- reproduced, not corrected.
     - id  = optic_strtoul(tok, NULL, 10)  -- base TEN (`addiu $6,$zero,0xa` @0x239dc).
     - data[i] = optic_strtoul(tok, NULL, 16) -- base SIXTEEN (`addiu $6,$zero,0x10` @0x23974),
       bounded by `sltiu $3,$16,0x8` @0x239f0, i.e. AT MOST 8 BYTES.
     - An absent or empty first token prints usage (`optic_cli_check_help("-h", ...)` @0x239c4).
     - id, the count and all 8 data bytes are pre-zeroed (four `sw $zero` @0x238c8-0x238d8).
   ⚠ THE REPLY HAS NO TRAILING SPACE, unlike every other verb in this driver: the oracle's
   literal is `errorcode=%d\n` (one occurrence in the whole .ko), not `errorcode=%d \n`.
   Do not "normalise" it against its siblings.
   ⚠ optic_strsep is a bare `j <strsep>` thunk in 7.5.1 (coverage_ledger_optic.txt:154,
   NO-BEHAVIOUR), so this calls the kernel's strsep directly.

   \param[in] p_dev     OPTIC device pointer
   \param[in] p_cmd     Input commands
   \param[in] bufsize_max Output buffer size
   \param[out] p_out    Output FD
*/
/*@ #FAITHFUL-999zzzzzzzzzzf5: `goidea' is registration NINE of optic_cli_misc_register in 7.5.1 -- the
   TAIL call `j optic_cli_command_add' @0x23b30, short name $LC32 = "goidea", long name
   $LC33 = "goi_dbg_event_add".  The oracle reaches its handler as `.text'+0x23880, i.e.
   same-TU with misc_register; we keep the body here and export it instead of moving it,
   because the move would drag the file-static optic_strtoul (its only user) along and
   that is a separate, larger change.  See W270 section 4 residual 2. */
int cli_goi_dbg_event_add(
	struct optic_device *p_dev,
	const char *p_cmd,
	const uint32_t bufsize_max,
	char *p_out)
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	int ret = 0;
	enum optic_errorcode fct_ret = (enum optic_errorcode) 0;
	uint32_t id = 0;
	uint32_t len = 0;
	uint8_t data[8];
	char *stringp, *token;

#ifndef OPTIC_DEBUG_DISABLE
	static const char usage[] =
		"Long Form: goi_dbg_event_add" OPTIC_CRLF
		"Short Form: goidea" OPTIC_CRLF
		OPTIC_CRLF
		"Input Parameter" OPTIC_CRLF
		"- uint32_t id" OPTIC_CRLF
		"- uint8_t data[] (hex)" OPTIC_CRLF
		OPTIC_CRLF
		"Output Parameter" OPTIC_CRLF
		"- enum optic_errorcode errorcode" OPTIC_CRLF
		OPTIC_CRLF;
#else
#undef usage
#define usage ""
#endif

	if ((ret = optic_cli_check_help(p_cmd, usage, bufsize_max, p_out)) >= 0) {
		return ret;
	}

	memset ( data, 0, sizeof(data) );

	if (bufsize_max != 0) {
		uint32_t left = bufsize_max;
		char *d = p_out;
		const char *s = p_cmd;

		do {
			*d = *s;
			left--;
			if (*d == 0)
				break;
			d++;
			s++;
		} while (left != 0);
	}

	stringp = p_out;
	token = strsep ( &stringp, " " );
	if ((token == NULL) || (strlen(token) == 0)) {
		return optic_cli_check_help("-h", usage, bufsize_max, p_out);
	}
	id = (uint32_t) optic_strtoul ( token, NULL, 10 );

	while ((token = strsep ( &stringp, " " )) != NULL) {
		if (strlen(token) == 0)
			break;
		if (len >= sizeof(data))
			break;
		data[len] = (uint8_t) optic_strtoul ( token, NULL, 16 );
		len++;
	}

	fct_ret = optic_fifo_write ( &(p_ctrl->event_worker),
				     &(p_ctrl->fifo_worker),
				     id, (void *) data, len );

	return sprintf(p_out, "errorcode=%d" OPTIC_CRLF, (int)fct_ret);
}

/**
   For a detailed description of the function, its arguments and return value
   please refer to the description in the header file 'drv_optic_cli_core.h'
*/
int optic_cli_init ( void )
{
	if (optic_cli_node_array != NULL) {
		OPTIC_DEBUG_WRN("CLI_Init already done.");
		return -1;
	}

	optic_cli_nodes_used = 0;
	/* count necessary number of nodes */
	optic_cli_nodes_number = 0;
	optic_cli_register_mode = CLI_COUNT;
	/*@ #FAITHFUL-999zzzzzzzzzzf5 (W270, task #362): THE ORACLE'S optic_cli_init @0x24074 (304 B) MAKES NO
	   optic_cli_command_add CALL AT ALL.  Its whole callee multiset is optic_debug_print
	   x5, optic_cli_misc_register x2, optic_cli_autogen_register x2, IFXOS_MemAlloc x1,
	   memset x1 -- two passes, misc before autogen in each, exactly the shape below.
	   Ours additionally called optic_cli_command_add six times (help/vig/goidea, once per
	   pass); all three verbs are registrations 1, 2 and 9 of optic_cli_misc_register in
	   7.5.1, so they move there and this function's callee set now equals the oracle's.
	   Behaviour is unchanged: misc_register is itself called in BOTH passes, so each verb
	   is still counted once and allocated once, and the node budget stays 151 x 2. */
	optic_cli_misc_register();
	optic_cli_autogen_register();

	if (optic_cli_nodes_number == 0) {
		OPTIC_DEBUG_ERR("command list empty");
		return -1;
	}

	OPTIC_DEBUG_MSG("allocate memory for %d nodes",
			optic_cli_nodes_number);

	optic_cli_node_array =
		IFXOS_MemAlloc(optic_cli_nodes_number * sizeof(struct cli_node));
	if (optic_cli_node_array == NULL) {
		OPTIC_DEBUG_ERR("memory allocation error");
		return -1;
	}
	memset ( optic_cli_node_array, 0,
		 optic_cli_nodes_number * sizeof(struct cli_node) );

	optic_cli_register_mode = CLI_ALLOCATE;
	/*@ #FAITHFUL-999zzzzzzzzzzf5: same removal in the ALLOCATE pass -- oracle @0x24158 / @0x24160. */
	optic_cli_misc_register();
	optic_cli_autogen_register();
	optic_cli_register_mode = CLI_ACTIVE;

	OPTIC_DEBUG_MSG("%d commands registered", optic_cli_nodes_used);

	return 0;
}

/**
   Detect spaces.
*/
/*@ ✅ 999zzzzz7 — BEHAVIOURALLY IDENTICAL TO 7.5.1, AND `ret_set --diff --strong' WILL KEEP
   FLAGGING IT ANYWAY. Recorded here so nobody "fixes" a difference that does not exist.
   The oracle's optic_cli_isspace @0x241a4 (56 B) accepts exactly the same four characters:
       241a8  addiu $2,$zero,0x20   / 241ac beq -> return 1      ' '
       241b4  addiu $2,$zero,0x9    / 241b8 beq -> return 1      '\t'
       241c0  addiu $2,$zero,0xa    / 241c4 beq -> return 1      '\n'
       241c8  xori  $4,$4,0xd                                    '\r' -- in the beq's DELAY SLOT
       241d0  sltiu $2,$4,0x1       (in the `jr $ra' delay slot) => 1 iff c was 0xd, else 0
   ⇒ the accepted set is {0x20, 0x09, 0x0a, 0x0d} on BOTH sides, and `seb $4,$4' @0x241a4 matches
   our `char' parameter. There is no '\v'/'\f' on either side, so this is NOT C isspace().
   ⚠ WHY THE DIFF ROW EXISTS AND IS NOT A DEFECT: the oracle computes the LAST comparison
   BRANCHLESSLY, so its return set resolves to `bool:0/1' plus the `const:1' early-out, while GCC
   gives us an explicit `return 0' and therefore a `const:0'. That is a CODE-SHAPE difference in
   how the same two values are produced — `ret_set' compares the SET of value-kinds, so it reports
   `ours-only const:0' forever. ⛔ Rewriting this as `return (c == 0xd) ? 1 : 0' to chase the
   emission would be METHOD 12's exact mistake (assert the PROPERTY, never the emission) and would
   make the function harder to read for no behavioural gain. */
STATIC int32_t optic_cli_isspace ( char c )
{
	if ((c == ' ') || (c == '\t') || (c == '\n') || (c == '\r'))
		return 1;
	return 0;
}

/**
   Remove leading, tailing and double whitespaces
   Arguments has to have only one space in between to get sure that the CLI
   comments are working correctly.
*/
STATIC char *optic_cli_remove_whitespaces ( char *str )
{
	char *buf = str;
	char *p_read, *p_write;
	int32_t i = 0;

	if (buf == NULL)
		return buf;

	/* remove leading whitespaces */
	while ((*buf) && (optic_cli_isspace(*buf))) {
		++buf;
	}

	/* remove double spaces in between and at the end */
	p_read = buf;
	p_write = buf;

	for (i = 0; *p_read != '\0'; ++p_read) {
		if (optic_cli_isspace(*p_read)) {
			if ((i == 0) && (*(p_read + 1) != '\0')) {
				*p_write = *p_read;
				p_write++;
				i++;
			}
		} else {
			i = 0;
			*p_write = *p_read;
			p_write++;
		}
	}

	/* Write string termination */
	if (p_write != p_read)
		*p_write = '\0';

	return buf;
}

/**
   Remove leading, tailing and double whitespaces
   Arguments has to have only one space in between to get sure that the CLI
   comments are working correctly.
*/
STATIC char *optic_cli_remove_prefix ( char *str, char *prefix,
				       int8_t length )
{
	char *buf;
	char *p_read, *p_write;
	int32_t i = 0;
	uint8_t l = 0;

	buf = str;
	if (buf == NULL)
		return buf;

	p_read = buf;
	p_write = buf;
	/* remove prefix at front */
	while (*p_read != '\0') {
		if (l < length) {
			/* prefix check */
			if (*p_read == prefix[l]) {
				l++;
			} else {
				for (i = 0; i < l; i++) {
					*p_write = prefix[i];
					p_write++;
				}
				l = length;

				*p_write = *p_read;
				p_write++;
			}
		} else {
			*p_write = *p_read;
			p_write++;
		}

		p_read++;
	}

	/* Write string termination */
	if (p_write != p_read)
		*p_write = '\0';

	return buf;
}

/**
   For a detailed description of the function, its arguments and return value
   please refer to the description in the header file 'drv_cli_cli.h'
*/
int optic_cli_command_execute ( struct optic_device *p_dev,
				char *buffer,
		                const uint32_t bufsize_max )
{
	struct cli_rectype rec = { NULL, 0, NULL };
	char *cmd = NULL;
	char *arg = NULL;
	enum cli_status kf;

	if (buffer == NULL) {
		return -1;
	}

	buffer = optic_cli_remove_whitespaces ( buffer );
	buffer = optic_cli_remove_prefix ( buffer, "cli_", 3 );

	cmd = buffer;
	arg = buffer;

	/* strip the command word */
	while (*arg) {
		if (optic_cli_isspace(*arg)) {
			*arg = 0;
			arg++;
			break;
		}
		arg++;
	}

	/*@ #FAITHFUL-999zzzzzzzzzzc9 -- the ORACLE'S TWO REPLIES, and neither said
	   "errorcode=-1". Decoded from optic_cli_command_execute @0x24374 (300 B):
	     24414  jal   optic_cli_key_find
	     2441c  bnez  $2,0x24468          non-zero -> the UNKNOWN-COMMAND arm
	     24428  beqz  $2,0x24448          func ptr NULL -> the FUNCTION-PTR arm
	     24448  $LC14 'errorcode=%d, but function ptr=%d' + newline
	     24454    move $6,$zero           a2 = 0
	     2445c    move $7,$zero           DELAY SLOT: a3 = 0  -- BOTH LITERALLY 0
	     24468  $LC15 'errorcode=%d (unknown command)' + newline
	     24474    move $6,$2              DELAY SLOT: a2 = key_find's RETURN
	   ⚠ The function-pointer arm prints two ZEROES, not -1 and not the pointer;
	     that is the oracle's own choice and it is reproduced, not tidied.
	   ⚠ The unknown-command arm publishes key_find's return, so the reply is
	     data-dependent where ours was a constant. */
	kf = optic_cli_key_find ( cmd, &rec );

	switch (kf) {
	case CLI_STATUS_OK:
		if (rec.func != NULL)
			return rec.func(p_dev, arg, bufsize_max, buffer);
		else
			return sprintf ( buffer,
			"errorcode=%d, but function ptr=%d" OPTIC_CRLF, 0, 0);
		break;

	default:
		return sprintf ( buffer,
			"errorcode=%d (unknown command)" OPTIC_CRLF, (int) kf);
	}

	return 0;
}

/**
   For a detailed description of the function, its arguments and return value
   please refer to the description in the header file 'drv_cli_cli.h'
*/
int optic_cli_command_add ( char const *short_name,
		            char const *long_name,
			    optic_cli_entry cli_entry)
{
	struct cli_rectype rec;

	if (optic_cli_register_mode == CLI_COUNT) {
		optic_cli_nodes_number += 2;
		return 0;
	}
	if (optic_cli_register_mode != CLI_ALLOCATE) {
		return -1;
	}

	rec.mask = 0;

	if (short_name == NULL) {
		OPTIC_DEBUG_ERR("short_name pointer is invalid");
		return -1;
	}

	if (long_name == NULL) {
		OPTIC_DEBUG_ERR("long_name pointer is invalid");
		return -1;
	}

	rec.func = cli_entry;
	rec.mask |= CLI_MASK_DEVICE;
	rec.help = long_name;

	switch (optic_cli_key_insert(short_name, &rec)) {
	case CLI_STATUS_KEY_INVALID:
		OPTIC_DEBUG_ERR("invalid key %s for %s", short_name, rec.help);
		return -1;
	case CLI_STATUS_DUPLICATE_KEY:
		OPTIC_DEBUG_WRN("duplicate key %s for %s", short_name,
				rec.help);
		/* this is non fatal error ;-)
		return -1; */
		break;
	case CLI_STATUS_MEM_EXHAUSTED:
		OPTIC_DEBUG_ERR("memory allocation error");
		return -1;
	case CLI_STATUS_OK:
		break;
	default:
		OPTIC_DEBUG_ERR("insert key aborted");
		return -1;
	}

	rec.mask |= CLI_MASK_LONG;
	rec.help = short_name;

	switch (optic_cli_key_insert ( long_name, &rec )) {
	case CLI_STATUS_KEY_INVALID:
		OPTIC_DEBUG_ERR("invalid key %s for %s", long_name, rec.help);
		return -1;
	case CLI_STATUS_DUPLICATE_KEY:
		OPTIC_DEBUG_ERR("duplicate key %s for %s", long_name, rec.help);
		return -1;
	case CLI_STATUS_MEM_EXHAUSTED:
		OPTIC_DEBUG_ERR("memory allocation error");
		return -1;
	case CLI_STATUS_OK:
		break;
	default:
		OPTIC_DEBUG_ERR("insert key aborted");
		return -1;
	}

	return 0;
}

/*
   For a detailed description of the function, its arguments and return value
   please refer to the description in the header file 'drv_cli_cli.h'
*/
int optic_cli_shutdown ( void )
{
	struct cli_node *tmp_root = optic_cli_node_array;

	optic_cli_register_mode = CLI_DELETE;

	/* set to NULL to disable future executions */
	optic_cli_root = NULL;
	optic_cli_node_array = NULL;

	IFXOS_MemFree(tmp_root);

	optic_cli_register_mode = CLI_COUNT;

	return 0;
}

/**
   sscanf implementation with uint8 support.
*/
int32_t optic_cli_sscanf ( const char *buf, char const *fmt, ... )
{
#ifndef _lint
	va_list marker;
#endif
	char const *q, *p, *a;
	char *r=0;
	const char *s = buf;
	int ret = 0, mode = 32, base = 10, array = 0, i;
	int *v32=0;
	short *v16=0;
	char *v8=0;
	unsigned int *vu32=0;
	unsigned short *vu16=0;
	unsigned char *vu8=0;
	char *ptr = NULL;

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

		if ((s == NULL) || (*s == 0))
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
			break;
		/* 32 bit */
		default:
			mode = 32;
			break;
		}

		/*@ #FAITHFUL-999zzzzzzzzzzj2 (W389 §5): base 0 for d/i/u (`move $fp,$zero' @0x247d8/0x247f0) — a leading 0
		   is octal and 0x/0X is hex, as stock parses them. */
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
			if (*a == 0)
				break;

			/*@ #FAITHFUL-999zzzzzzzzzzj2: a SIGNED char (`seb' @0x2482c); plain char is unsigned under
			   6.12's -funsigned-char. */
			array = (signed char) optic_strtol(a, NULL, 10);
			if (array > 256)
				array = 0;

			do {
				a++;
				if (*a == ']') {
					a++;
					break;
				}
			} while (*a);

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
			if (r == NULL)
				break;

			q = s;
			do {
				if ((*q != ' ') && (*q != '\t'))
					break;
				q++;
			} while (*q);

			if (*q == 0)
				break;

			do {

				if ((*q == ' ') || (*q == '\t') ||
				    (*q != '\n') || (*q != '\r'))
				    	break;

				*r++ = *q++;
			} while(*q);
			s = q;
			*r = 0;
			ret++;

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
				if (v8 == NULL)
					break;

				for (i = 0; i < array; i++) {
					if ((s == NULL) || (*s == 0))
						break;

					ptr = NULL;
					v8[i] = (char) optic_strtol(s, &ptr,
								    base);

					if (ptr == NULL) {
						s = NULL;
						ret++;
						break;
					}
					while ((*ptr == ' ') || (*ptr == '\t')
					     ||(*ptr == '\n') || (*ptr == '\r'))
						ptr++;

					s = ptr;
					ret++;
				}
				break;
			case 16:
#ifndef _lint
				v16 = va_arg(marker, short *);
#endif
				if (v16 == NULL)
					break;

				for (i = 0; i < array; i++) {
					if ((s == NULL) || (*s == 0))
						break;

					ptr = NULL;
					v16[i] = (short) optic_strtol(s, &ptr,
					                              base);

					if (ptr == NULL) {
						s = NULL;
						ret++;
						break;
					}
					while ((*ptr == ' ') || (*ptr == '\t')
					     ||(*ptr == '\n') || (*ptr == '\r'))
						ptr++;

					s = ptr;
					ret++;
				}
				break;
			case 32:
#ifndef _lint
				v32 = va_arg(marker, int *);
#endif
				if (v32 == NULL)
					break;

				for (i = 0; i < array; i++) {
					if ((s == NULL) || (*s == 0))
						break;

					ptr = NULL;
					v32[i] = (int) optic_strtol(s, &ptr,
								    base);

					if (ptr == NULL) {
						s = NULL;
						ret++;
						break;
					}
					while ((*ptr == ' ') || (*ptr == '\t')
					     ||(*ptr == '\n') || (*ptr == '\r'))
						ptr++;

					s = ptr;
					ret++;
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
				if (vu8 == NULL)
					break;

				for (i = 0; i < array; i++) {
					if ((s == NULL) || (*s == 0))
						break;

					ptr = NULL;
					vu8[i] = (unsigned char)
						 optic_strtol(s, &ptr, base);


					if (ptr == NULL) {
						s = NULL;
						ret++;
						break;
					}
					while ((*ptr == ' ') || (*ptr == '\t')
					     ||(*ptr == '\n') || (*ptr == '\r'))
						ptr++;

					s = ptr;
					ret++;
				}
				break;
			case 16:
#ifndef _lint
				vu16 = va_arg(marker, unsigned short *);
#endif

				if (vu16 == NULL)
					break;

				for (i = 0; i < array; i++) {
					if ((s == NULL) || (*s == 0))
						break;

					ptr = NULL;
					vu16[i] = (unsigned short)
						  optic_strtol(s, &ptr, base);

					if (ptr == NULL) {
						s = NULL;
						ret++;
						break;
					}
					while ((*ptr == ' ') || (*ptr == '\t')
					     ||(*ptr == '\n') || (*ptr == '\r'))
						ptr++;

					s = ptr;
					ret++;
				}
				break;

			case 32:
#ifndef _lint
				vu32 = va_arg(marker, unsigned int *);
#endif
				if (vu32 == NULL)
					break;

				for (i = 0; i < array; i++) {
					if ((s == NULL) || (*s == 0))
						break;

					ptr = NULL;
					vu32[i] = (unsigned int)
						  optic_strtol(s, &ptr, base);

					if (ptr == NULL) {
						s = NULL;
						ret++;
						break;
					}
					while ((*ptr == ' ') || (*ptr == '\t')
					     ||(*ptr == '\n') || (*ptr == '\r'))
						ptr++;

					s = ptr;
					ret++;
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

		if (a != (p + 1))
			p = a;

		if (*p == 0)
			break;
	}

SF_END:

#ifndef _lint
	va_end(marker);
#endif

	return ret;
}

int optic_cli_check_help ( const char *p_cmds, const char *p_usage,
			   const uint32_t bufsize_max, char *p_out)
{
	if ((p_cmds == NULL) || (p_usage == NULL))
		return -1;

	if ((strstr(p_cmds, "-h")) || (strstr(p_cmds, "--help")) ||
	    (strstr(p_cmds, "/h")) || (strstr(p_cmds, "-?"))) {
		if (strlen(p_usage) < bufsize_max)
			return sprintf(p_out, "%s", p_usage);
		else
			return 0;
	}

	return -1;
}

#endif                          /* INCLUDE_CLI_SUPPORT */

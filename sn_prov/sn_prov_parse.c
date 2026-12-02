/* SafeNet provisioning line parser. Plain C: shared by Zephyr, ESP-IDF and the
 * host test (test_sn_prov_parse.c). See sn_prov_proto.h. */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "sn_prov_proto.h"

/* SN_ID_* ranges from safenet_proto.h, repeated so this file has no deps. */
#define ANCHOR_MIN 1
#define ANCHOR_MAX 63
#define WEAR_MIN   64
#define WEAR_MAX   254

const char *sn_prov_role_name(int role)
{
	switch (role) {
	case SN_ROLE_ROOT:
		return "root";
	case SN_ROLE_ANCHOR:
		return "anchor";
	case SN_ROLE_WEARABLE:
		return "wearable";
	default:
		return "unset";
	}
}

static int role_from(const char *s, size_t n)
{
	if (n == 4 && strncmp(s, "root", 4) == 0) {
		return SN_ROLE_ROOT;
	}
	if (n == 6 && strncmp(s, "anchor", 6) == 0) {
		return SN_ROLE_ANCHOR;
	}
	if (n == 8 && strncmp(s, "wearable", 8) == 0) {
		return SN_ROLE_WEARABLE;
	}
	return -1;
}

/* Parses a decimal or 0x-hex number of exactly n chars. */
static bool num_from(const char *s, size_t n, long *out)
{
	char buf[16];
	char *end;

	if (n == 0 || n >= sizeof(buf)) {
		return false;
	}
	memcpy(buf, s, n);
	buf[n] = '\0';
	*out = strtol(buf, &end, 0);
	return *end == '\0' && *out >= 0;
}

static int hexval(char c)
{
	if (c >= '0' && c <= '9') {
		return c - '0';
	}
	c = (char)tolower((unsigned char)c);
	return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static bool key_from(const char *s, size_t n, uint8_t key[SN_PROV_KEY_LEN])
{
	if (n != 2 * SN_PROV_KEY_LEN) {
		return false;
	}
	for (size_t i = 0; i < SN_PROV_KEY_LEN; i++) {
		int hi = hexval(s[2 * i]), lo = hexval(s[2 * i + 1]);

		if (hi < 0 || lo < 0) {
			return false;
		}
		key[i] = (uint8_t)(hi << 4 | lo);
	}
	return true;
}

static const char *skip_ws(const char *p)
{
	while (*p == ' ' || *p == '\t') {
		p++;
	}
	return p;
}

static size_t word_len(const char *p)
{
	size_t n = 0;

	while (p[n] && p[n] != ' ' && p[n] != '\t' && p[n] != '\r' && p[n] != '\n') {
		n++;
	}
	return n;
}

/* "ESP?" or "ESP <command>" (p, n: that first word): the line for the ESP32
 * goes in out->fwd, checked here so a typo is refused by the nRF at once. */
static void parse_esp(const char *p, size_t n, struct sn_prov_cmd *out)
{
	struct sn_prov_cmd inner;
	const char *rest = skip_ws(p + n);
	size_t len = strlen(rest);

	while (len && (rest[len - 1] == '\r' || rest[len - 1] == '\n' || rest[len - 1] == ' ' ||
		       rest[len - 1] == '\t')) {
		len--;
	}
	out->kind = SN_CMD_BAD;
	if (n == 4) { /* "ESP?" */
		if (len) {
			out->err = "ESP? takes no arguments";
			return;
		}
		memcpy(out->fwd, "SN?", 4);
		out->kind = SN_CMD_ESP;
		return;
	}
	if (!len) {
		out->err = "SN ESP needs a command: SN ESP? or SN ESP SET|ERASE ...";
		return;
	}
	if (len + 4 > sizeof(out->fwd)) {
		out->err = "ESP command too long";
		return;
	}
	memcpy(out->fwd, "SN ", 3);
	memcpy(out->fwd + 3, rest, len);
	out->fwd[3 + len] = '\0';
	sn_prov_parse(out->fwd, &inner);
	if (inner.kind == SN_CMD_BAD) {
		out->err = inner.err;
	} else if (inner.kind != SN_CMD_SET && inner.kind != SN_CMD_ERASE &&
		   inner.kind != SN_CMD_QUERY) {
		out->err = "the ESP32 takes SET, ERASE or ?";
	} else {
		out->kind = SN_CMD_ESP;
	}
	if (out->kind != SN_CMD_ESP) {
		memset(out->fwd, 0, sizeof(out->fwd));
	}
}

void sn_prov_parse(const char *line, struct sn_prov_cmd *out)
{
	const char *p = skip_ws(line);
	size_t n;

	memset(out, 0, sizeof(*out));
	out->company = -1;
	out->id = -1;
	out->role = SN_ROLE_UNSET;

	if (strncmp(p, "SN?", 3) == 0 && word_len(p) == 3) {
		out->kind = SN_CMD_QUERY;
		return;
	}
	if (strncmp(p, "SN", 2) != 0 || (p[2] != ' ' && p[2] != '\t')) {
		out->kind = SN_CMD_NONE;
		return;
	}
	p = skip_ws(p + 2);
	n = word_len(p);

	if (n == 5 && strncmp(p, "ERASE", 5) == 0) {
		const char *rest = skip_ws(p + 5);

		if (*rest && *rest != '\r' && *rest != '\n') {
			out->kind = SN_CMD_BAD;
			out->err = "ERASE takes no arguments";
		} else {
			out->kind = SN_CMD_ERASE;
		}
		return;
	}
	if (n >= 3 && strncmp(p, "ESP", 3) == 0 && (n == 3 || (n == 4 && p[3] == '?'))) {
		parse_esp(p, n, out);
		return;
	}
	if (n == 4 && strncmp(p, "BOOT", 4) == 0) {
		out->kind = SN_CMD_BOOT;
		return;
	}
	if (!(n == 3 && strncmp(p, "SET", 3) == 0)) {
		out->kind = SN_CMD_BAD;
		out->err = "unknown command";
		return;
	}

	out->kind = SN_CMD_SET;
	p = skip_ws(p + 3);
	while (*p && *p != '\r' && *p != '\n') {
		size_t w = word_len(p);
		const char *eq = memchr(p, '=', w);

		if (eq == NULL) {
			out->kind = SN_CMD_BAD;
			out->err = "expected key=value";
			return;
		}
		size_t kl = (size_t)(eq - p);
		const char *v = eq + 1;
		size_t vl = w - kl - 1;

		if (kl == 7 && strncmp(p, "company", 7) == 0) {
			if (!num_from(v, vl, &out->company)) {
				out->kind = SN_CMD_BAD;
				out->err = "bad company";
				return;
			}
		} else if (kl == 3 && strncmp(p, "key", 3) == 0) {
			if (!key_from(v, vl, out->key)) {
				out->kind = SN_CMD_BAD;
				out->err = "key must be 32 hex digits";
				return;
			}
			out->has_key = true;
		} else if (kl == 2 && strncmp(p, "id", 2) == 0) {
			if (!num_from(v, vl, &out->id)) {
				out->kind = SN_CMD_BAD;
				out->err = "bad id";
				return;
			}
		} else if (kl == 4 && strncmp(p, "role", 4) == 0) {
			out->role = role_from(v, vl);
			if (out->role < 0) {
				out->role = SN_ROLE_UNSET;
				out->kind = SN_CMD_BAD;
				out->err = "bad role";
				return;
			}
		} else {
			out->kind = SN_CMD_BAD;
			out->err = "unknown key";
			return;
		}
		p = skip_ws(p + w);
	}
}

const char *sn_prov_check_set(const struct sn_prov_cmd *c, int my_role)
{
	if (c->kind != SN_CMD_SET) {
		return "not a SET";
	}
	if (c->company < SN_PROV_COMPANY_MIN || c->company > SN_PROV_COMPANY_MAX) {
		return "company must be 0x0001..0xFFFE";
	}
	if (my_role == SN_ROLE_ROOT) { /* ESP32: role decides, no id, no key */
		if (c->role != SN_ROLE_ROOT && c->role != SN_ROLE_ANCHOR) {
			return "ESP32 needs role=root or role=anchor";
		}
		if (c->id >= 0 || c->has_key) {
			return "ESP32 takes no id or key";
		}
		return NULL;
	}
	if (c->role != SN_ROLE_UNSET && c->role != my_role) {
		return "role does not match this firmware";
	}
	if (my_role == SN_ROLE_ANCHOR && (c->id < ANCHOR_MIN || c->id > ANCHOR_MAX)) {
		return "anchor id must be 1..63";
	}
	if (my_role == SN_ROLE_WEARABLE && (c->id < WEAR_MIN || c->id > WEAR_MAX)) {
		return "wearable id must be 64..254";
	}
	if (my_role == SN_ROLE_ANCHOR && c->has_key) {
		return "anchors take no key";
	}
	return NULL;
}

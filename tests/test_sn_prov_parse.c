/* Host test: tests/run.sh (or cc -std=c11 -Wall -Wextra -Isn_prov tests/test_sn_prov_parse.c sn_prov/sn_prov_parse.c) */
#include <stdio.h>
#include <string.h>
#include "sn_prov_proto.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

#define KEY "00112233445566778899aabbccddeeff"

int main(void)
{
	struct sn_prov_cmd c;

	sn_prov_parse("SN?", &c);             CHECK(c.kind == SN_CMD_QUERY);
	sn_prov_parse("  SN?\r\n", &c);       CHECK(c.kind == SN_CMD_QUERY);
	sn_prov_parse("SN??", &c);            CHECK(c.kind == SN_CMD_NONE);
	sn_prov_parse("", &c);                CHECK(c.kind == SN_CMD_NONE);
	sn_prov_parse("call 64", &c);         CHECK(c.kind == SN_CMD_NONE); /* root console command */
	sn_prov_parse("remind 64 1", &c);     CHECK(c.kind == SN_CMD_NONE); /* root console command */
	sn_prov_parse("SNX", &c);             CHECK(c.kind == SN_CMD_NONE);
	sn_prov_parse("SN ERASE", &c);        CHECK(c.kind == SN_CMD_ERASE);
	sn_prov_parse("SN ERASE now", &c);    CHECK(c.kind == SN_CMD_BAD);
	sn_prov_parse("SN BOOT\n", &c);       CHECK(c.kind == SN_CMD_BOOT);
	sn_prov_parse("SN FOO", &c);          CHECK(c.kind == SN_CMD_BAD);

	/* wearable */
	sn_prov_parse("SN SET company=0x1234 id=65 key=" KEY, &c);
	CHECK(c.kind == SN_CMD_SET && c.company == 0x1234 && c.id == 65 && c.has_key);
	CHECK(c.key[0] == 0x00 && c.key[1] == 0x11 && c.key[15] == 0xff);
	CHECK(sn_prov_check_set(&c, SN_ROLE_WEARABLE) == NULL);
	CHECK(sn_prov_check_set(&c, SN_ROLE_ANCHOR) != NULL);  /* id 65 + key */
	CHECK(sn_prov_check_set(&c, SN_ROLE_ROOT) != NULL);
	sn_prov_parse("SN SET company=4660 id=200", &c);
	CHECK(c.company == 0x1234 && !c.has_key && sn_prov_check_set(&c, SN_ROLE_WEARABLE) == NULL);
	sn_prov_parse("SN SET company=0x1234 id=65 key=00112233", &c);            CHECK(c.kind == SN_CMD_BAD);
	sn_prov_parse("SN SET company=0x1234 id=65 key=" "zz112233445566778899aabbccddeeff", &c);
	CHECK(c.kind == SN_CMD_BAD);
	sn_prov_parse("SN SET company=0x1234 id=65 key=" "00112233445566778899AABBCCDDEEFF", &c);
	CHECK(c.kind == SN_CMD_SET && c.key[10] == 0xaa);

	/* anchor nRF */
	sn_prov_parse("SN SET company=0x04D2 id=3\r", &c);
	CHECK(c.kind == SN_CMD_SET && c.company == 1234 && c.id == 3);
	CHECK(sn_prov_check_set(&c, SN_ROLE_ANCHOR) == NULL);
	sn_prov_parse("SN SET company=0x04D2 id=3 key=" KEY, &c);
	CHECK(sn_prov_check_set(&c, SN_ROLE_ANCHOR) != NULL);
	sn_prov_parse("SN SET company=7 role=wearable id=3", &c);
	CHECK(sn_prov_check_set(&c, SN_ROLE_ANCHOR) != NULL);

	/* ESP32 */
	sn_prov_parse("SN SET company=7 role=root", &c);
	CHECK(c.kind == SN_CMD_SET && c.role == SN_ROLE_ROOT && sn_prov_check_set(&c, SN_ROLE_ROOT) == NULL);
	sn_prov_parse("SN SET company=7 role=anchor", &c);  CHECK(sn_prov_check_set(&c, SN_ROLE_ROOT) == NULL);
	sn_prov_parse("SN SET company=7 role=root id=3", &c); CHECK(sn_prov_check_set(&c, SN_ROLE_ROOT) != NULL);
	sn_prov_parse("SN SET company=7", &c);              CHECK(sn_prov_check_set(&c, SN_ROLE_ROOT) != NULL);

	/* SN ESP: forwarded to an anchor's ESP32 */
	sn_prov_parse("SN ESP?", &c);           CHECK(c.kind == SN_CMD_ESP && strcmp(c.fwd, "SN?") == 0);
	sn_prov_parse("SN ESP?\r\n", &c);       CHECK(c.kind == SN_CMD_ESP && strcmp(c.fwd, "SN?") == 0);
	sn_prov_parse("SN ESP ERASE\r", &c);    CHECK(c.kind == SN_CMD_ESP && strcmp(c.fwd, "SN ERASE") == 0);
	sn_prov_parse("SN ESP SET company=0xFFFE role=anchor", &c);
	CHECK(c.kind == SN_CMD_ESP && strcmp(c.fwd, "SN SET company=0xFFFE role=anchor") == 0);
	sn_prov_parse("SN  ESP   SET company=7 role=anchor  \n", &c);
	CHECK(c.kind == SN_CMD_ESP && strcmp(c.fwd, "SN SET company=7 role=anchor") == 0);
	sn_prov_parse("SN ESP ?", &c);          CHECK(c.kind == SN_CMD_BAD); /* "SN ?" isn't a command */
	sn_prov_parse("SN ESP", &c);            CHECK(c.kind == SN_CMD_BAD && c.err);
	sn_prov_parse("SN ESP? now", &c);       CHECK(c.kind == SN_CMD_BAD);
	sn_prov_parse("SN ESP BOOT", &c);       CHECK(c.kind == SN_CMD_BAD); /* flashed with esptool */
	sn_prov_parse("SN ESP ESP?", &c);       CHECK(c.kind == SN_CMD_BAD && c.fwd[0] == 0);
	sn_prov_parse("SN ESP SET company=5 colour=red", &c); CHECK(c.kind == SN_CMD_BAD && c.err);
	sn_prov_parse("SN ESPX", &c);           CHECK(c.kind == SN_CMD_BAD);
	sn_prov_parse("SN ESP SET company=7 role=anchor xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx", &c);
	CHECK(c.kind == SN_CMD_BAD);
	sn_prov_parse("SN ESP SET company=7 role=anchor", &c); /* the ESP32 still checks the rest */
	CHECK(c.kind == SN_CMD_ESP);

	/* ranges and junk */
	sn_prov_parse("SN SET company=0 id=3", &c);        CHECK(sn_prov_check_set(&c, SN_ROLE_ANCHOR) != NULL);
	sn_prov_parse("SN SET company=0xFFFF id=3", &c);   CHECK(sn_prov_check_set(&c, SN_ROLE_ANCHOR) != NULL);
	sn_prov_parse("SN SET company=0xFFFE id=3", &c);   CHECK(sn_prov_check_set(&c, SN_ROLE_ANCHOR) == NULL);
	sn_prov_parse("SN SET id=3", &c);                  CHECK(sn_prov_check_set(&c, SN_ROLE_ANCHOR) != NULL);
	sn_prov_parse("SN SET company=5 id=64", &c);       CHECK(sn_prov_check_set(&c, SN_ROLE_ANCHOR) != NULL);
	sn_prov_parse("SN SET company=5 id=255", &c);      CHECK(sn_prov_check_set(&c, SN_ROLE_WEARABLE) != NULL);
	sn_prov_parse("SN SET company=-5 id=3", &c);       CHECK(c.kind == SN_CMD_BAD);
	sn_prov_parse("SN SET company=12x id=3", &c);      CHECK(c.kind == SN_CMD_BAD);
	sn_prov_parse("SN SET company", &c);               CHECK(c.kind == SN_CMD_BAD);
	sn_prov_parse("SN SET company=5 colour=red", &c);  CHECK(c.kind == SN_CMD_BAD);
	sn_prov_parse("SN SET company=5 role=king", &c);   CHECK(c.kind == SN_CMD_BAD);
	sn_prov_parse("SN SET company=123456789012345678 id=3", &c); CHECK(c.kind == SN_CMD_BAD);

	printf("%s (%d checks, %d failures)\n", fails ? "FAILED" : "all passed", checks, fails);
	return fails != 0;
}

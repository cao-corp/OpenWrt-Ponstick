/* SPDX-License-Identifier: GPL-2.0-only */
/*@ crypt_test.c — pins lib/sha512crypt (W1355, TASKS #792 O1): crypt_sha512, musl's SHA-512 crypt imported into the tree, which
 * ag_auth.c calls instead of crypt(3), gives the C library's crypt() bytes for every key x setting below, and the known answers
 * of an independent implementation.
 *
 *   keys      empty, one byte, the token's shape (32 hex digits), Drepper's "Hello world!", non-ASCII bytes, 72, 100 and 256
 *             bytes (musl's limit) and 257 bytes (refused)
 *   settings  the one omng makes ("$6$" + 16 characters of ag_auth.c's alphabet), an empty / short / over-long (cut to 16) salt,
 *             a closing '$', the rounds= forms (in range, clamped up to 1000, zero-prefixed) and the refused ones (empty, not a
 *             number, over 9999999, unterminated, ':' / '\n' in the salt)
 *   KAT       for every key up to 256 bytes x every setting libxcrypt and musl both accept, the value the host's libxcrypt gave
 *             (perl crypt(), 2026-11-17); plus Drepper's SHA-crypt.txt vectors and musl's own self-test vector
 * Runs under qemu (make test-agent). Exit 0 = every case equal; 1 = a difference, printed. */
#include "sha512crypt/sha512crypt.h"
#include <crypt.h>
#include <stdio.h>
#include <string.h>

static char g_long[5][300];
static const char *K[] = { "", "a", "0123456789abcdef0123456789abcdef", "Hello world!", "\xc3\xa9t\xc3\xa9 \xff\x80\x01\x7f",
			   g_long[0], g_long[1], g_long[2], g_long[3] };
static const unsigned K_LONG[] = { 72, 100, 256, 257 };
static const char *S[] = { "$6$", "$6$abc", "$6$./0123456789ABCD", "$6$Zz9.yXwVuT/sRqPo", "$6$0123456789abcdefGHIJ", "$6$abc$",
			   "$6$rounds=1000$roundsalt", "$6$rounds=5001$x",
			   /* musl-only forms (libxcrypt refuses or reads them otherwise): no KAT, crypt() equality only */
			   "$6$rounds=10$roundstoolow", "$6$rounds=0005000$zp", "$6$rounds=$x", "$6$rounds=x$y", "$6$rounds=10000000$x",
			   "$6$rounds=5000", "$6$a:b", "$6$a\nb" };
#define NK (sizeof K / sizeof K[0])
#define NS (sizeof S / sizeof S[0])
struct kat { unsigned k, s; const char *h; };
static const struct kat KAT[] = {
	{ 0, 0, "$6$$/chiBau24cE26QQVW3IfIe68Xu5.JQ4E8Ie7lcRLwqxO5cxGuBhqF2HmTL.zWJ9zjChg3yJYFXeGBQ2y3Ba1d1" },
	{ 0, 1, "$6$abc$mJP3a6FyA8uCnzRtlnNypPwjnvpi5TP9qOrInzrfDmwxUQG38PkpCPdqfTb8JQfAngapMxeim4AZ..hSdRRzD." },
	{ 0, 2, "$6$./0123456789ABCD$IImi/8C23SLwnDaK2S8DTEMH/3KW6Igex2IOHp9wXa820WHog08jKHoa5mJlorJRfxYWAb7IRio5giuLvIumP0" },
	{ 0, 3, "$6$Zz9.yXwVuT/sRqPo$kbawcWyNyhT2sqkOIBzWt/wbGEGTneix8fMwBzB.x1ADsP5Te5tPCXzD/ZnLbNJxVU2fSMRlo87a6T9FDUp7f0" },
	{ 0, 4, "$6$0123456789abcdef$F2ysjt5Ng5qVz2/gDtbz.ycdictosXpZ7Xsgu8PlbAws/.ekNFWz9XrSKXBI0tVYfdxX.nsVfGs7qe4jMrOWH0" },
	{ 0, 5, "$6$abc$mJP3a6FyA8uCnzRtlnNypPwjnvpi5TP9qOrInzrfDmwxUQG38PkpCPdqfTb8JQfAngapMxeim4AZ..hSdRRzD." },
	{ 0, 6, "$6$rounds=1000$roundsalt$ixaIItv7n9jHl3ULEEcHk8f62wDU6/2GusZzUYmMII9rqZ7ZW1Q2xGrB7bbiTtgOQPa071qW/YzmFBNz445k3/" },
	{ 0, 7, "$6$rounds=5001$x$hVgpeO7hVAjdq63vtwPqaSyfOvQCHnQdSWiQx9wY8nuvBtm2ryKib7zcaEXLHsgcoY.S2ut9FNgDxEYp6eaf0." },
	{ 1, 0, "$6$$ek/ucQg0IM8SQLyD2D66mpoW0vAF26eA0/pqoN95V.F0nZh1IFuENNo0OikacRkDBk5frNqziMYMdVVrQ0o.51" },
	{ 1, 1, "$6$abc$nlhAD6nGlGRMDj1Sphvkk9r/6E8dgKu7aqKErMwZ3U3A1onV461eE5jl9tfrBIm/M2o5cPL52lhAdhLA0OvUD/" },
	{ 1, 2, "$6$./0123456789ABCD$kTs4iVPy11xsVp4uaA0MkMgz5ttgTbQVRSbIex7Or3hm0PxH064.ccLLdi185w4Dg6X3jQ4mv8z1Ku8ymj0hl/" },
	{ 1, 3, "$6$Zz9.yXwVuT/sRqPo$2G52wKFsIPA3Y66spVmGlMqO/9QCLYBLHdiQ3gmmKXV.0nGw7/N9TMZyRy3PAnfpJWndAmPpNP8uSOL.KmZo8/" },
	{ 1, 4, "$6$0123456789abcdef$qn2kMgR/Cs9pZI2hZfok3cbi0oHyRjH7NUyfGhPKp6EBvlZWbL3JMmASYlyEBxhP4jB3zti0119AKDkHdAVHI0" },
	{ 1, 5, "$6$abc$nlhAD6nGlGRMDj1Sphvkk9r/6E8dgKu7aqKErMwZ3U3A1onV461eE5jl9tfrBIm/M2o5cPL52lhAdhLA0OvUD/" },
	{ 1, 6, "$6$rounds=1000$roundsalt$2xLEPafiEp/n/P5YYGQ4KScO/MmHDCVtg36HH/teBKwHiSkLfcZaxxTI1sON6524CGikVFZVw0JeMVou8MDbZ1" },
	{ 1, 7, "$6$rounds=5001$x$jCE8X1iBbJbUFCJ6ZxosT8TL94vRp34JOl/vE0usSKTMmTeVULLWqMw6nmUKSFFj/y3VyWOPzWkMuq7YiLzYd1" },
	{ 2, 0, "$6$$MvpsWUjZRwqLqOIYRjsX/I9/ryE4JZnlg6Bg3aeTitRBYKNUJJD3H5ITpgTa4G/OigWGD9N7XkNegfiSBsQ1Q0" },
	{ 2, 1, "$6$abc$eZL52BWv3cdx/XYe8orluFXUAgvfqKjbVvgR0wT7HsrXFJKLk4bjR.J0fcJTEeAaWFVIZ4Ds0T72pbFzm8/2V/" },
	{ 2, 2, "$6$./0123456789ABCD$a./zGWubp7/aEC3cwyFH415SqLqLRKK3sGzJE9f3RqaHXuKZ45rAByy2ZU/2Co7agAdQytsX4PmzRNt7pL93O0" },
	{ 2, 3, "$6$Zz9.yXwVuT/sRqPo$FjUREIRT.zBuJpiQVmti06NIuv6jrD6nbCbElq.sAyRzaeIYu.S3U8eSAJK1ZudldvlpTRztvI/Jh6385pZQ40" },
	{ 2, 4, "$6$0123456789abcdef$OK/FLDRBojeJSmwZhnZA87u7vz9xD2h82Gs5buDQX4ouJtrsUDCereXzAMWZuV69g3qD40hUqwNjFbu5Ody1a/" },
	{ 2, 5, "$6$abc$eZL52BWv3cdx/XYe8orluFXUAgvfqKjbVvgR0wT7HsrXFJKLk4bjR.J0fcJTEeAaWFVIZ4Ds0T72pbFzm8/2V/" },
	{ 2, 6, "$6$rounds=1000$roundsalt$zYYceT4idFN/RedMiZjHhfaBuqb5yM9XxfNKmoAXhocwGtW3bOn/kfgcjiqk7SMTP9J3AlkWhO7EJoAVzCqHc/" },
	{ 2, 7, "$6$rounds=5001$x$HsyW6ZOG5GG3d7I0i6gVmlmaAvo6/yUWbfUJuO7o0QERQsBGwiZ1MBJ6pvMAs9rklbdGHvLDahqjS2Ts2xuWD0" },
	{ 3, 0, "$6$$.SKR9BCFmNlzTpsFbxLHKPVAMUdqxN8.85WISsmC.fRIPfZ78cePl/wQJcKzjcsDe8rRtdaVxJHS/E1LzWy3./" },
	{ 3, 1, "$6$abc$GCTGv8BAYFK9TuIDXKHVUoVaWzmkdLPay1r1GJAxMKQQ6z7t2Tmm65U/P.hZAegWFrLmTkbtZjkq60zEQBj03." },
	{ 3, 2, "$6$./0123456789ABCD$/tKp35.f.QpKqJ940Wu9pURY.Rg/cj7PvSG0OCy6aBFfNciieFm5W9IBhVH8qryLOsn0dAvIdmEFafMbY57NK1" },
	{ 3, 3, "$6$Zz9.yXwVuT/sRqPo$bGWt0zrVJNQ1f4AP8MfkzJIOnACtvDIwZvL1BzzqEeCocgHPF77DmA/NKICQXdSL0iDXO1CZ.z6DYC/2hW659." },
	{ 3, 4, "$6$0123456789abcdef$borNQb4Q87VhdsvRUrkAIOI29SOnSTZO9jyfh/XM94.IMNGHlu0GpQpzVx3iZCsDJYlnrC7J6GaF9MVSlWdEi." },
	{ 3, 5, "$6$abc$GCTGv8BAYFK9TuIDXKHVUoVaWzmkdLPay1r1GJAxMKQQ6z7t2Tmm65U/P.hZAegWFrLmTkbtZjkq60zEQBj03." },
	{ 3, 6, "$6$rounds=1000$roundsalt$BQwBLmhU.FoE/ZRFqV.bN18rw8WUxs8OeIdqIkd4td8brXPORvFjgmPG4trp6hpSN328kdFBcv6MxEcVA2C5h/" },
	{ 3, 7, "$6$rounds=5001$x$BxrlMO.Eml23bx8a4nLKBxD66qwDFgJvG6yqLYbZO8Hg1seoqx3dcCEP4R1nyzMrWqO5gbjCi6qA79FrEt3Id0" },
	{ 4, 0, "$6$$nZnpj//PBdhlJrRdU/27k16KwCQuVnfNigVodU08cXhUNINcKjk4Jg6agjZyFsYc7YX0baASfr.4vOo4MXXwE/" },
	{ 4, 1, "$6$abc$5QEKQzCby4w5xg7AWUaz1aGHJwd2BPy4ScPIY6rW0a6bQJ0mImhXi/XBgDCLCd6kONiBXQ0AvrFYiVa59ZVYy0" },
	{ 4, 2, "$6$./0123456789ABCD$GdKAOC0fGQX10P8K8RPNSAUdW87vEGQr.HhlPEl/sogzcVIFyCr.ymJUoQiQrRfsZKpnfT2zEeM0C3YZDWrjL1" },
	{ 4, 3, "$6$Zz9.yXwVuT/sRqPo$KnTBaKwU/A7P0ZmkSQ5/nq3K5xoy.24B7g/r1zHBOvqwF8AsV5p3W5rR7g4nM3WfElDOA8QeJsZx71YsW/EVA." },
	{ 4, 4, "$6$0123456789abcdef$XfvMtfanANcYQ7TmlULU7jYnQE5DaGvQdGTxr/PWu/4Tkoxocfq9i6zpzulmXMqd8Dz6l6GNSoSYob/WeApOl." },
	{ 4, 5, "$6$abc$5QEKQzCby4w5xg7AWUaz1aGHJwd2BPy4ScPIY6rW0a6bQJ0mImhXi/XBgDCLCd6kONiBXQ0AvrFYiVa59ZVYy0" },
	{ 4, 6, "$6$rounds=1000$roundsalt$VdtKA0R6jRWhQ14pCRYumtQJHymLJpwJ6BQyHs7UaLAct2ncFBqb2nCf6NO/XZXlblmCQDemaAhyE4tgVjtqe1" },
	{ 4, 7, "$6$rounds=5001$x$YUb568S5.gBW5jslPFw6CxmIir4Iih9h7QDoLgRUA7BpKkpcEt4TWF/vu64jf7.0nY3plMyLArj3lmW3IJMYG0" },
	{ 5, 0, "$6$$nL6mZrB8MXCcVKtQHFPljk2q9ul..HwZmCDTWhLZn5.O6gIy9YpDW8XF1cTktPEZn7rxQEsoI9KSkrFEBMwXx." },
	{ 5, 1, "$6$abc$bUiYCURQr0ZdADogbzq9tpzekBje5G1C8RYRFK7Au5jUb4okJl3NJDPucXtl3BjHsiGq.oTIpImDS5kiBg41j." },
	{ 5, 2, "$6$./0123456789ABCD$nbaAP4tm9MdhKWIXaPZOw2PnLWjrVYlPDsihuJhfuBh.werGh5dLke34CqSRbxgi.2Yw5BL6Wb33Wih/6TKHo0" },
	{ 5, 3, "$6$Zz9.yXwVuT/sRqPo$PN0.hxVoWX6ORuvzcraTMFn2NWdFICeBmohWsLZlf5PBNez08eAqkx1Bqh0sM6TManmqFXUl2X/2qz2ealGWX." },
	{ 5, 4, "$6$0123456789abcdef$YzKw/YlvH/7jTAi3zlUAf4hr5b0LaLgztNGeTLg328YdurBtkr55WhUcYKUmkyYKgmZQqYEmW2MIeqLuCKy7H0" },
	{ 5, 5, "$6$abc$bUiYCURQr0ZdADogbzq9tpzekBje5G1C8RYRFK7Au5jUb4okJl3NJDPucXtl3BjHsiGq.oTIpImDS5kiBg41j." },
	{ 5, 6, "$6$rounds=1000$roundsalt$SVsH8vx7gOKcRPr6nBLZY6gkZ.BU50Z8.lV74iQUP/uOhbTWQeLcNRtmLrsLEyi4lTXj7sm81w9Pdl/UsKA53/" },
	{ 5, 7, "$6$rounds=5001$x$ywMPL.gGKDhVCRASP3PdGHDMcgFVQqgJ.OjTvGpnbwQzblm9NQyfMcZBac4y3GxVnFXMLSz837vn/ttAKU9Yh." },
	{ 6, 0, "$6$$xsIxwHwIWHBA8eQZ9t4Tjyj4xdyFL/8LU1CZNTNhQbqZyIUuIqyhRYm8kYZaIbFw5IRzsi/5ndVg1OggoYzmo/" },
	{ 6, 1, "$6$abc$Ra9ZVoC5Zu0HMALKvFuJguiikf7CAYLaButg35kb/PKthu6yFil1/hB2YUrZDlQIVcUvq4P.8Zjwig7snRQCV/" },
	{ 6, 2, "$6$./0123456789ABCD$URL5W4fcbmKr8M5M/5D.dzW8CW7LpAvyhdFEem.I/wgKl3Ku0ONhQ1eM6VBobvl4YUYUJc.a/n5Hv90iPvY1B0" },
	{ 6, 3, "$6$Zz9.yXwVuT/sRqPo$uvQD/obnhnuBmMsL6pw7n4xepguou/5dPOxvUtCiG7cgGvY8T5y.kh4O1i6BE8ah5DMYoiZ5gwk64CZXzknMA1" },
	{ 6, 4, "$6$0123456789abcdef$2Ap2XYIU0kXybBPKMpFfjjPikq45JxCUNNUVlzWG.Zlrbt8IugAuG5QwqYa8LmFe6mxd5Lo8FqfvdZTaJKDlr." },
	{ 6, 5, "$6$abc$Ra9ZVoC5Zu0HMALKvFuJguiikf7CAYLaButg35kb/PKthu6yFil1/hB2YUrZDlQIVcUvq4P.8Zjwig7snRQCV/" },
	{ 6, 6, "$6$rounds=1000$roundsalt$62sSwJP7r8qqCosRlBc.1XuxekTZ2/z.K8PbCOtfFw2XyzRBzBKbRX9cGth2uGTeamJwizoSjUfhoI5ZOz4bT." },
	{ 6, 7, "$6$rounds=5001$x$5RvRRJEil.tonEeqqXs7OxM3rrvuCKwV2u8528WaBYUUnB66NhgHJT7xwhbu/BPqAVU.jdLrHnp7XR2f0d2Nq1" },
	{ 7, 0, "$6$$H9mG9l39BW1wp4Tdi07vsYi.7rL7znMfLFJdMBLyzINMWGxM45ry1BqT2nQ6bSmbngVW3hrvmDI9j3IMRnFO5/" },
	{ 7, 1, "$6$abc$BDnUaVDEo1eZFuWhu2ZFABd8KKmM.od1IDttGLXF1Edo6KlvouaZ8c6qT9eoVlJaRKVnSkUSjSEFuBAMDA7Yy0" },
	{ 7, 2, "$6$./0123456789ABCD$ovYM5AUrRzJlapFOJGT63Y3FJzDpEAwQ4Ir9q.ZNi.VYEk/hovnZ2vEVFIOGf2xTlcnl40HFtaqqVf0g.jagv/" },
	{ 7, 3, "$6$Zz9.yXwVuT/sRqPo$2TK2XEC.zXeMeCAaLzjfAT86iHpJvdPET.jMtFIsSlEXxtM.rjuFuQOrw9eARtRTVJXRj3A9QZ7ofqrF3j8Ft0" },
	{ 7, 4, "$6$0123456789abcdef$teHAZR4EygiA2g8AM36gM.k5Z57xurUv07P9GmlA6GjEGvBeZTeJZ1iXRIioHSVFaOlWwVamIu/tD3DwNzIdX1" },
	{ 7, 5, "$6$abc$BDnUaVDEo1eZFuWhu2ZFABd8KKmM.od1IDttGLXF1Edo6KlvouaZ8c6qT9eoVlJaRKVnSkUSjSEFuBAMDA7Yy0" },
	{ 7, 6, "$6$rounds=1000$roundsalt$PJaCffPjazwRB.igl90Z8cHwsqFVAd76gMpkyKuHtMYaSwm03khPIOez44A5GOsgAQO/uY3ujbLSXDdKqanXm1" },
	{ 7, 7, "$6$rounds=5001$x$PcOp8LmivoSDC6oL/xLEmUfzPgEVVcyAJbXp2Zh8wDv1MCFRadsolWBZbRVb9p2kxNjhOIh3Qx5qE/zCvyQN10" },
};
/* Drepper, SHA-crypt.txt (the reference's test vectors) and musl's self-test vector (src/crypt/crypt_sha512.c) */
static const struct { const char *key, *set, *h; } REF[] = {
	{ "Hello world!", "$6$saltstring",
	  "$6$saltstring$svn8UoSVapNtMuq1ukKS4tPQd8iKwSMHWjl/O817G3uBnIFNjnQJuesI68u4OTLiBFdcbYEdFCoEOfaS35inz1" },
	{ "Hello world!", "$6$rounds=10000$saltstringsaltstring",
	  "$6$rounds=10000$saltstringsaltst$OW1/O6BYHV6BcXZu8QVeXbDWra3Oeqh0sbHbbMCVNSnCM/UrjmM0Dp8vOuZeHBy/YTBmSK6H9qs/y3RnOaw5v." },
	{ "Xy01@#\x01\x02\x80\x7f\xff\r\n\x81\t !", "$6$rounds=1234$abc0123456789$",
	  "$6$rounds=1234$abc0123456789$BCpt8zLrc/RcyuXmCDOE1ALqMXB2MH6n1g891HhFj8.w7LxGv.FTkqq6Vxc/km3Y0jE0j24jY5PIv/oOu6reg1" },
};

static const char *show(const char *h) { return h ? h : "(null)"; }

int main(void)
{
	static const char pat[] = "0123456789abcdefghijklmnopqrstuvwxyz";
	unsigned fails = 0, cases = 0;
	for (unsigned l = 0; l < 4; l++) {
		for (unsigned i = 0; i < K_LONG[l]; i++) g_long[l][i] = pat[i % 36];
		g_long[l][K_LONG[l]] = 0;
	}
	/* 1. the routine == crypt(), every key x setting (crypt()'s buffer copied before the next call reuses it) */
	for (unsigned k = 0; k < NK; k++)
		for (unsigned s = 0; s < NS; s++) {
			char out[SHA512CRYPT_OUT], viacrypt[SHA512CRYPT_OUT];
			const char *c = crypt(K[k], S[s]);
			int cnull = !c;
			if (c) snprintf(viacrypt, sizeof viacrypt, "%s", c);
			const char *d = crypt_sha512(K[k], S[s], out);
			cases++;
			if (cnull != !d || (d && strcmp(d, viacrypt))) {
				printf("FAIL equal key#%u setting#%u: crypt %s, direct %s\n", k, s, cnull ? "(null)" : viacrypt, show(d));
				fails++;
			}
		}
	/* 2. the known answers */
	for (unsigned i = 0; i < sizeof KAT / sizeof KAT[0]; i++) {
		char out[SHA512CRYPT_OUT];
		const char *d = crypt_sha512(K[KAT[i].k], S[KAT[i].s], out);
		cases++;
		if (!d || strcmp(d, KAT[i].h)) {
			printf("FAIL kat key#%u setting#%u: got %s, libxcrypt %s\n", KAT[i].k, KAT[i].s, show(d), KAT[i].h);
			fails++;
		}
	}
	for (unsigned i = 0; i < sizeof REF / sizeof REF[0]; i++) {
		char out[SHA512CRYPT_OUT];
		const char *d = crypt_sha512(REF[i].key, REF[i].set, out);
		cases++;
		if (!d || strcmp(d, REF[i].h)) {
			printf("FAIL ref #%u: got %s, expected %s\n", i, show(d), REF[i].h);
			fails++;
		}
	}
	/* 3. the refusals stay refusals: a 257-byte key and the refused settings give no "$6$" hash */
	{
		char out[SHA512CRYPT_OUT];
		const char *d = crypt_sha512(K[8], S[2], out);
		cases++;
		if (d && !strncmp(d, "$6$", 3)) { printf("FAIL a 257-byte key was hashed: %s\n", d); fails++; }
		for (unsigned s = 10; s < NS; s++) {
			d = crypt_sha512(K[3], S[s], out);
			cases++;
			if (d && !strncmp(d, "$6$", 3)) { printf("FAIL setting#%u was accepted: %s\n", s, d); fails++; }
		}
	}
	printf("crypt_test: %u case(s), %u difference(s)\n", cases, fails);
	return fails ? 1 : 0;
}

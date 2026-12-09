/*--------
 * Module :			multibyte.c
 *
 * Description:		New Multibyte related additional function.
 *
 *					Create 2001-03-03 Eiji Tokuya
 *					New Create 2001-09-16 Eiji Tokuya
 *--------
 */

#include "multibyte.h"
#include "misc.h"
#include "connection.h"
#include "statement.h"
#include "pgapifunc.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#ifndef	WIN32
#include <locale.h>
#include <langinfo.h>
#ifdef	HAVE_XLOCALE_H
#include <xlocale.h>	/* newlocale() and nl_langinfo_l() on macOS */
#endif
#endif
#ifndef	TRUE
#define	TRUE	1
#endif

typedef struct pg_CS
{
	char   *name;
	int		code;
} pg_CS;

static pg_CS CS_Table[] =
{
	{ "SQL_ASCII",	SQL_ASCII },
	{ "EUC_JP",	EUC_JP },
	{ "EUC_CN",	EUC_CN },
	{ "EUC_KR",	EUC_KR },
	{ "EUC_TW",	EUC_TW },
	{ "JOHAB",	JOHAB },	/* since 7.3 */
	{ "UTF8",	UTF8 },		/* since 7.2 */
	{ "MULE_INTERNAL",MULE_INTERNAL },
	{ "LATIN1",	LATIN1 },
	{ "LATIN2",	LATIN2 },
	{ "LATIN3",	LATIN3 },
	{ "LATIN4",	LATIN4 },
	{ "LATIN5",	LATIN5 },
	{ "LATIN6",	LATIN6 },
	{ "LATIN7",	LATIN7 },
	{ "LATIN8",	LATIN8 },
	{ "LATIN9",	LATIN9 },
	{ "LATIN10",	LATIN10 },
	{ "WIN1256",	WIN1256 },	/* Arabic since 7.3 */
	{ "WIN1258",	WIN1258 },	/* Vietnamese since 8.1 */
	{ "WIN866",	WIN866 },	/* since 8.1 */
	{ "WIN874",	WIN874 },	/* Thai since 7.3 */
	{ "KOI8",	KOI8R },
	{ "WIN1251",	WIN1251 },	/* Cyrillic */
	{ "WIN1252",	WIN1252 },	/* Western Europe since 8.1 */
	{ "ISO_8859_5", ISO_8859_5 },
	{ "ISO_8859_6", ISO_8859_6 },
	{ "ISO_8859_7", ISO_8859_7 },
	{ "ISO_8859_8", ISO_8859_8 },
	{ "WIN1250",	WIN1250 },	/* Central Europe */
	{ "WIN1253",	WIN1253 },	/* Greek since 8.2 */
	{ "WIN1254",	WIN1254 },	/* Turkish since 8.2 */
	{ "WIN1255",	WIN1255 },	/* Hebrew since 8.2 */
	{ "WIN1257",	WIN1257 },	/* Baltic(North Europe) since 8.2 */

	{ "EUC_JIS_2004", EUC_JIS_2004},	/* EUC for SHIFT-JIS-2004 Japanese, since 8.3 */
	{ "SJIS",	SJIS },
	{ "BIG5",	BIG5 },
	{ "GBK",	GBK },		/* since 7.3 */
	{ "UHC",	UHC },		/* since 7.3 */
	{ "GB18030",	GB18030 },	/* since 7.3 */
	{ "SHIFT_JIS_2004", SHIFT_JIS_2004 },	/* SHIFT-JIS-2004 Japanese, standard JIS X 0213, since 8.3 */
	{ "OTHER",	OTHER }
};

static pg_CS CS_Alias[] =
{
	{ "UNICODE",	UTF8 },
	{ "TCVN",	WIN1258 },
	{ "ALT",	WIN866 },
	{ "WIN",	WIN1251 },
	{ "KOI8R",	KOI8R },
	{ "OTHER",	OTHER }
};

int
pg_CS_code(const char *characterset_string)
{
	int i, c = -1, enc_no;

	/*
	 *	The server accepts many spellings of an encoding name (WIN950,
	 *	Windows950 and big-5 for BIG5, Shift_JIS for SJIS, ...).  Let
	 *	libpq map the name to the official one, as derive_locale_encoding()
	 *	does, so that the driver scans the text the same way the server
	 *	does.  Otherwise an alias falls through to OTHER and a multibyte
	 *	encoding is scanned as single-byte.
	 */
	if ((enc_no = pg_char_to_encoding(characterset_string)) >= 0)
		characterset_string = pg_encoding_to_char(enc_no);
	for(i = 0; CS_Table[i].code != OTHER; i++)
	{
		if (0 == stricmp(characterset_string, CS_Table[i].name))
		{
			c = CS_Table[i].code;
			break;
		}
	}
	if (c < 0)
	{
		for(i = 0; CS_Alias[i].code != OTHER; i++)
		{
			if (0 == stricmp(characterset_string, CS_Alias[i].name))
			{
				c = CS_Alias[i].code;
				break;
			}
		}
	}
	if (c < 0)
		c = OTHER;
	return (c);
}

char *
check_client_encoding(const ConnectionClass *conn, const pgNAME conn_settings)
{
	const char *cptr, *sptr = NULL, *cmd_end = NULL;
	char   *rptr;
	BOOL	allowed_cmd = TRUE;
	int	step = 0;
	size_t	len = 0;
	ssize_t	next_cmd;

	if (NAME_IS_NULL(conn_settings))
		return NULL;
	for (cptr = SAFE_NAME(conn_settings); *cptr; cptr++)
	{
		/*
		 * Find the end of each command as CC_send_settings() does, so that
		 * a semicolon inside a literal, a quoted identifier, a dollar quote
		 * or a comment does not start a new command.
		 */
		if (NULL == cmd_end || cptr > cmd_end)
		{
			SC_scanQueryAndCountParams(cptr, conn, &next_cmd, NULL, NULL, NULL);
			cmd_end = (next_cmd >= 0 ? cptr + next_cmd : cptr + strlen(cptr));
			allowed_cmd = TRUE;
			step = 0;
		}
		if (cptr == cmd_end)
			continue;
		if (!allowed_cmd)
			continue;
		if (isspace((unsigned char) *cptr))
			continue;
		switch (step)
		{
			case 0:
				if (0 != strnicmp(cptr, "set", 3))
				{
					allowed_cmd = FALSE;
					continue;
				}
				step++;
				cptr += 3;
				break;
			case 1:
				if (0 != strnicmp(cptr, "client_encoding", 15))
				{
					allowed_cmd = FALSE;
					continue;
				}
				step++;
				cptr += 15;
				if ('=' == *cptr)
					cptr--;
				break;
			case 2:
				if (0 == strnicmp(cptr, "to", 2))
					cptr += 2;
				else if (0 == strnicmp(cptr, "=", 1))
					;
				else
				{
					allowed_cmd = FALSE;
					continue;
				}
				step++;
				break;
			case 3:
				if (LITERAL_QUOTE == *cptr)
				{
					cptr++;
					for (sptr = cptr; *cptr && *cptr != LITERAL_QUOTE; cptr++) ;
				}
				else
				{
					for (sptr = cptr; ';' != *cptr && IS_NOT_SPACE(*cptr); cptr++) ;
				}
				len = cptr - sptr;
				if (';' == *cptr)
					cptr--;
				step++;
				break;
		}
		if ('\0' == *cptr)
			break;
	}
	if (!sptr)
		return NULL;
	rptr = malloc(len + 1);
	if (!rptr)
		return NULL;
	memcpy(rptr, sptr, len);
	rptr[len] = '\0';
	MYLOG(0, "extracted a client_encoding '%s' from conn_settings\n", rptr);
	return rptr;
}

int
pg_mb_maxlen(int characterset_code)
{
	switch (characterset_code)
	{
		case UTF8:
			return 4;
		case EUC_TW:
			return 4;
		case EUC_JIS_2004:
		case EUC_JP:
		case GB18030:
			return 3;
		case SHIFT_JIS_2004:
		case SJIS:
		case BIG5:
		case GBK:
		case UHC:
		case EUC_CN:
		case EUC_KR:
		case JOHAB:
			return 2;
		default:
			return 1;
	}
}

/*
 * Most lead byte rules below follow the server's pg_*_mblen().  Except in
 * BIG5, a byte is taken as a trail byte only if it lies in the encoding's
 * trail range (at least never below 0x40, or never below 0x80 for the EUC
 * family), so that a quote, an escape or a parameter marker following a
 * lead byte is seen as itself and gets escaped.  The server rejects such a
 * sequence in those encodings.  BIG5 takes any byte but zero after a lead
 * byte, because the server does (see there).
 */
#define	MB_TRAIL_40(c)	((c) >= 0x40 && (c) != 0x7f && (c) <= 0xfe)
#define	MB_TRAIL_80(c)	((c) >= 0x80 && (c) <= 0xfe)
/*
 * JOHAB's hanja and symbol rows take a trail byte from 0x31 to 0x7e or
 * 0x91 to 0xfe, so its range starts lower than any other encoding's here.
 * It takes 0x3b, 0x3d and 0x3f, which are ';', '=' and '?': reading one of
 * those as itself would end the character early and have the rest of the
 * statement scanned as SQL.
 */
#define	MB_TRAIL_JOHAB(c)	((c) >= 0x31 && (c) != 0x7f && (c) <= 0xfe)

static int
pg_CS_stat(int stat,unsigned int character,int characterset_code)
{
	if (character == 0)
		stat = 0;
	switch (characterset_code)
	{
		case UTF8:
			{
				if (stat < 2 &&
					character >= 0x80)
				{
					if (character >= 0xfc)
						stat = 6;
					else if (character >= 0xf8)
						stat = 5;
					else if (character >= 0xf0)
						stat = 4;
					else if (character >= 0xe0)
						stat = 3;
					else if (character >= 0xc0)
						stat = 2;
				}
				else if (stat >= 2 &&
					character > 0x7f)
					stat--;
				else
					stat=0;
			}
			break;
/* SHIFT_JIS_2004 Support. */
			case SHIFT_JIS_2004:
			{
				if (stat < 2 &&
					character >= 0x81 && character <= 0x9f)
					stat = 2;
				else if (stat < 2 &&
					character >= 0xe0 && character <= 0xef)
					stat = 2;
				else if (stat < 2 &&
					character >= 0xf0 && character <= 0xfc)
					stat = 2;
				else if (stat == 2 && MB_TRAIL_40(character))
					stat = 1;
				else
					stat = 0;
			}
			break;
/* Shift-JIS Support. */
			case SJIS:
			{
				if (stat < 2 &&
					character >= 0x80 &&
					!(character >= 0xa1 &&
					character <= 0xdf))	/* half-width katakana */
					stat = 2;
				else if (stat == 2 && MB_TRAIL_40(character))
					stat = 1;
				else
					stat = 0;
			}
			break;
/*
 * Chinese Big5 Support.  The server checks only that the second byte
 * isn't zero, and its conversions to EUC_TW and MULE_INTERNAL compute a
 * character from any second byte.  A quote after a lead byte is therefore
 * part of the character for the server, and doubling it would end the
 * literal.
 */
		case BIG5:
			{
				if (stat < 2 &&
					character > 0x7F)
					stat = 2;
				else if (stat == 2)
					stat = 1;
				else
					stat = 0;
			}
			break;
/* Chinese GBK Support. */
		case GBK:
/* Korian UHC Support. */
		case UHC:
			{
				if (stat < 2 &&
					character > 0x7F)
					stat = 2;
				else if (stat == 2 && MB_TRAIL_40(character))
					stat = 1;
				else
					stat = 0;
			}
			break;

		case EUC_JIS_2004:
			/* 0x8f is JIS X 0212 + JIS X 0213(2) 3 byte */
			/* 0x8e is JIS X 0201 2 byte */
			/* 0xa0-0xff is JIS X 0213(1) 2 byte */
		case EUC_JP:
			/* 0x8f is JIS X 0212 3 byte */
			/* 0x8e is JIS X 0201 2 byte */
			/* 0xa0-0xff is JIS X 0208 2 byte */
			{
				if (stat < 3 &&
					character == 0x8f)	/* JIS X 0212 */
					stat = 3;
				else
				if (stat != 2 &&
					(character == 0x8e ||
					character > 0xa0))	/* Half Katakana HighByte & Kanji HighByte */
					stat = 2;
				else if (stat == 2 && MB_TRAIL_80(character))
					stat = 1;
				else
					stat = 0;
			}
			break;

/* EUC_CN, EUC_KR Support */
		case EUC_CN:
		case EUC_KR:
			{
				if (stat < 2 &&
					character > 0x7f)	/* the server takes any byte >= 0x80 as a lead byte */
					stat = 2;
				else if (stat == 2 && MB_TRAIL_80(character))
					stat = 1;
				else
					stat = 0;
			}
			break;
/* Korean JOHAB Support. Same length rule as the server's pg_johab_mblen(). */
		case JOHAB:
			/* 0x8f is 3 byte */
			/* 0x80-0xff otherwise is 2 byte (Hangul lead bytes start at 0x84) */
			{
				if (stat < 2 &&
					character == 0x8f)
					stat = 3;
				else if (stat < 2 &&
					character > 0x7f)
					stat = 2;
				else if (stat >= 2 && MB_TRAIL_JOHAB(character))
					stat--;
				else
					stat = 0;
			}
			break;
		case EUC_TW:
			{
				if (stat < 4 &&
					character == 0x8e)
					stat = 4;
				else if (stat == 4 &&
					character > 0xa0)
					stat = 3;
				else if (stat == 3 &&
					character > 0xa0)
					stat = 2;
				else if (stat < 2 &&
					character > 0x7f)	/* the server takes any byte >= 0x80 as a lead byte */
					stat = 2;
				else if (stat == 2 && MB_TRAIL_80(character))
					stat = 1;
				else
					stat = 0;
			}
			break;
			/*Chinese GB18030 support.Added by Bill Huang <bhuang@redhat.com> <bill_huanghb@ybb.ne.jp>*/
		case GB18030:
			/*
			 * 2 byte: lead 0x81-0xfe, trail 0x40-0x7e or 0x80-0xfe.
			 * 4 byte: lead, 0x30-0x39, 0x81-0xfe, 0x30-0x39.
			 * stat 4 and 3 count the 3rd and 4th bytes of a 4 byte char.
			 */
			{
				if (stat < 2 && character > 0x7f)
					stat = 2;
				else if (stat == 2)
				{
					if (character >= 0x30 && character <= 0x39)
						stat = 4;
					else if (MB_TRAIL_40(character))
						stat = 1;
					else
						stat = 0;
				}
				else if (stat == 4)
				{
					if (MB_TRAIL_80(character))
						stat = 3;
					else
						stat = 0;
				}
				else if (stat == 3)
				{
					if (character >= 0x30 && character <= 0x39)
						stat = 1;
					else
						stat = 0;
				}
				else
					stat = 0;
			}
			break;
		default:
			{
				stat = 0;
			}
			break;
	}
	return stat;
}

/*
 *	This function is used to know the encoding corresponding to
 *	the current locale.
 */
const char *
derive_locale_encoding(const char *dbencoding)
{
	const char *wenc = NULL;
#ifdef	WIN32
	int	acp;
#else
	const char *loc, *ptr;
	char	locbuf[128];
#endif /* WIN32 */

	if (wenc = getenv("PGCLIENTENCODING"), NULL != wenc) /* environmnt variable */
		return wenc;
#ifdef	WIN32
	/*
	 *	dbencoding may be NULL when the server didn't report its
	 *	client_encoding (PQparameterStatus() returns NULL then).
	 *	_stricmp()/_strnicmp() abort on a NULL argument.
	 */
	acp = GetACP();
	if (acp >= 1251 && acp <= 1258)
	{
		if (dbencoding && stricmp(dbencoding, "SQL_ASCII") == 0)
			return wenc;
	}
	switch (acp)
	{
		case 932:
			wenc = "SJIS";
			break;
		case 936:
			wenc = "GBK";
			break;
		case 949:
			wenc = "UHC";
			break;
		case 950:
			wenc = "BIG5";
			break;
		case 1250:
			wenc = "WIN1250";
			break;
		case 1251:
			wenc = "WIN1251";
			break;
		case 1256:
			wenc = "WIN1256";
			break;
		case 1252:
			if (dbencoding && strnicmp(dbencoding, "LATIN", 5) == 0)
				break;
			wenc = "WIN1252";
			break;
		case 1258:
			wenc = "WIN1258";
			break;
		case 1253:
			wenc = "WIN1253";
			break;
		case 1254:
			wenc = "WIN1254";
			break;
		case 1255:
			wenc = "WIN1255";
			break;
		case 1257:
			wenc = "WIN1257";
			break;
	}
#else
	/*
	 *	Derive the encoding from the codeset part of the current locale.
	 *	Don't call setlocale(LC_CTYPE, ""): that changes the locale of
	 *	the whole process and races with other threads.  Query the
	 *	application's locale instead and copy it at once; if it names no
	 *	codeset (e.g. "C", the default when the application never set a
	 *	locale), look at the environment variables setlocale() would use.
	 */
	locbuf[0] = '\0';
	if ((loc = setlocale(LC_CTYPE, NULL)) != NULL)
		strncpy_null(locbuf, loc, sizeof(locbuf));
	if (NULL == strchr(locbuf, '.'))
	{
		if (((loc = getenv("LC_ALL")) != NULL && loc[0]) ||
			((loc = getenv("LC_CTYPE")) != NULL && loc[0]) ||
			((loc = getenv("LANG")) != NULL && loc[0]))
			strncpy_null(locbuf, loc, sizeof(locbuf));
	}
	loc = locbuf;
	if ((ptr = strchr(loc, '.')) != NULL)
	{
		int enc_no;

		ptr++;
		if ((enc_no= pg_char_to_encoding(ptr)) >= 0)
			wenc = pg_encoding_to_char(enc_no);
		MYLOG(0, "locale=%s enc=%s\n", loc, wenc ? wenc : "(null)");
	}
#endif /* WIN32 */
	return wenc;
}

#ifndef	WIN32
/*
 *	Code sets that the C library reports for a multibyte locale under a
 *	name that libpq does not know, with the encoding they are scanned in.
 *	Compare encoding_match_list in the server's chklocale.c.
 */
static pg_CS Codeset_Alias[] =
{
	{ "BIG5-HKSCS",	BIG5 },
	{ "BIG5HKSCS",	BIG5 },
	{ "CP950",	BIG5 },
	{ "GB2312",	EUC_CN },
	{ "CP936",	GBK },
	{ "CP949",	UHC },
	{ "CP932",	SJIS },
	{ "PCK",	SJIS },
	{ "WINDOWS-31J",	SJIS },
	{ "SHIFT_JISX0213",	SHIFT_JIS_2004 },
	{ "OTHER",	OTHER }
};

/* The encoding of a code set name, or OTHER if the driver knows none. */
static int
codeset_to_code(const char *codeset)
{
	int	i, c = pg_CS_code(codeset);

	for (i = 0; OTHER == c && Codeset_Alias[i].code != OTHER; i++)
	{
		if (0 == stricmp(codeset, Codeset_Alias[i].name))
			c = Codeset_Alias[i].code;
	}
	return c;
}
#endif /* WIN32 */

/*
 *	The character set code corresponding to the current locale, i.e.
 *	the encoding of the strings passed through the ANSI entry points.
 */
int
derive_locale_encoding_code(void)
{
	const char *wenc;
#ifndef	WIN32
	const char *loc, *ptr;
	char	locbuf[128];
	locale_t	lc;
	int	code = OTHER;

	/*
	 *	The name of a locale need not give its code set: glibc's zh_TW
	 *	is a BIG5 locale and zh_HK a BIG5-HKSCS one.  If a connection
	 *	string there is read as single-byte text, a '}' that is the second
	 *	byte of a character ends a braced value.  So when the name gives
	 *	no code set the driver knows, ask the C library for the code set
	 *	of the locale.  The environment stands in only for the C or POSIX
	 *	locale, which an application has when it never set one.
	 *
	 *	derive_locale_encoding() goes by the name only, because it
	 *	also chooses client_encoding.
	 */
	if (NULL == getenv("PGCLIENTENCODING"))
	{
		locbuf[0] = '\0';
		if ((loc = setlocale(LC_CTYPE, NULL)) != NULL)
			strncpy_null(locbuf, loc, sizeof(locbuf));
		if (!locbuf[0] || 0 == strcmp(locbuf, "C") ||
			0 == strcmp(locbuf, "POSIX"))
		{
			if (((loc = getenv("LC_ALL")) != NULL && loc[0]) ||
				((loc = getenv("LC_CTYPE")) != NULL && loc[0]) ||
				((loc = getenv("LANG")) != NULL && loc[0]))
				strncpy_null(locbuf, loc, sizeof(locbuf));
		}
		if ((ptr = strchr(locbuf, '.')) != NULL)
			code = codeset_to_code(ptr + 1);
		if (OTHER == code &&
			(lc = newlocale(LC_CTYPE_MASK, locbuf, (locale_t) 0)) != 0)
		{
			code = codeset_to_code(nl_langinfo_l(CODESET, lc));
			freelocale(lc);
		}
		MYLOG(0, "locale=%s code=%d\n", locbuf, code);
		return OTHER == code ? SQL_ASCII : code;
	}
#endif /* WIN32 */
	wenc = derive_locale_encoding(NULL_STRING);

	return wenc ? pg_CS_code(wenc) : SQL_ASCII;
}

void encoded_str_constr(encoded_str *encstr, int ccsc, const char *str)
{
	encstr->ccsc = ccsc;
	encstr->encstr = (const UCHAR *) str;
	encstr->pos = -1;
	encstr->ccst = 0;
}
int encoded_nextchar(encoded_str *encstr)
{
	int	chr;

	if (encstr->pos >= 0 && !encstr->encstr[encstr->pos])
		return 0;
	chr = encstr->encstr[++encstr->pos];
	encstr->ccst = pg_CS_stat(encstr->ccst, (unsigned int) chr, encstr->ccsc);
	return chr;
}
ssize_t encoded_position_shift(encoded_str *encstr, size_t shift)
{
	encstr->pos += shift;
	return encstr->pos;
}
int encoded_byte_check(encoded_str *encstr, size_t abspos)
{
	int	chr;

	chr = encstr->encstr[encstr->pos = abspos];
	encstr->ccst = pg_CS_stat(encstr->ccst, (unsigned int) chr, encstr->ccsc);
	return chr;
}

/*
 * Test braced connection-string values in locales whose names don't give
 * the code set.
 *
 * connstring-mbcs checks that the ANSI driver refuses a braced value in
 * which a multibyte lead byte precedes 0x7d ('}'), with the encoding set
 * by PGCLIENTENCODING. Without that variable the driver takes the encoding
 * of the connection string from the locale. glibc names its Big5 locales
 * zh_TW (code set BIG5) and zh_HK (code set BIG5-HKSCS, a name libpq does
 * not know). A driver that goes by the name reads the connection string
 * as single-byte there, so the 0x7d ends the value and the rest of it is
 * parsed as further keywords.
 *
 * The client encoding follows the name of the locale, so zh_TW keeps
 * SQL_ASCII.
 *
 * The test needs both locales with a Big5 code set, and is skipped where
 * they are not installed that way (macOS has zh_TW without a code set).
 * On Windows the driver takes the encoding from the ANSI code page, not
 * from the locale, so the test is skipped there too.
 */
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef WIN32
#include <langinfo.h>
#include <strings.h>
#endif

#include "common.h"

/* U+5F13 in Big5 and in Big5-HKSCS: the trailing byte is 0x7d */
#define BIG5_CHAR_WITH_7D	"\xa4\x7d"

static char ansi_dsn[256];

/*
 * Connect with connparams in the current locale. When expected is NULL,
 * check that the connection string is refused; otherwise check that
 * client_encoding has the value expected. Return FALSE if the DSN does
 * not exist.
 */
static BOOL
check_connect(const char *label, const char *connparams,
			  const char *expected)
{
	SQLRETURN	rc;
	SQLHENV		henv = SQL_NULL_HENV;
	SQLHDBC		hdbc = SQL_NULL_HDBC;
	SQLHSTMT	hstmt = SQL_NULL_HSTMT;
	SQLCHAR		value[256];
	SQLLEN		ind = 0;
	char		connstr[1024];

	snprintf(connstr, sizeof(connstr), "DSN=%s;%s", ansi_dsn, connparams);

	rc = SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &henv);
	if (!SQL_SUCCEEDED(rc))
	{
		fprintf(stderr, "SQLAllocHandle(SQL_HANDLE_ENV) failed\n");
		exit(1);
	}

	rc = SQLSetEnvAttr(henv, SQL_ATTR_ODBC_VERSION,
					   (SQLPOINTER) SQL_OV_ODBC3, 0);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLSetEnvAttr failed", SQL_HANDLE_ENV, henv);
		exit(1);
	}

	rc = SQLAllocHandle(SQL_HANDLE_DBC, henv, &hdbc);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLAllocHandle(SQL_HANDLE_DBC) failed",
				   SQL_HANDLE_ENV, henv);
		exit(1);
	}

	rc = SQLDriverConnect(hdbc, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
	if (!SQL_SUCCEEDED(rc))
	{
		SQLCHAR		sqlstate[6] = "";
		SQLINTEGER	nativeerror;
		SQLCHAR		msg[512] = "";
		SQLSMALLINT	msglen;

		SQLGetDiagRec(SQL_HANDLE_DBC, hdbc, 1, sqlstate, &nativeerror,
					  msg, sizeof(msg), &msglen);
		if (strcmp((char *) sqlstate, "IM002") == 0)
			return FALSE;
		/* only the parser's refusal counts, not any failure to connect */
		if (expected == NULL &&
			strstr((char *) msg, "Connection string parse error") != NULL)
		{
			printf("%s: refused, %s\n", label, (char *) msg);
			SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
			SQLFreeHandle(SQL_HANDLE_ENV, henv);
			return TRUE;
		}
		printf("%s: FAILED - %s=%s\n", label, (char *) sqlstate,
			   (char *) msg);
		exit(1);
	}

	rc = SQLAllocHandle(SQL_HANDLE_STMT, hdbc, &hstmt);
	CHECK_CONN_RESULT(rc, "SQLAllocHandle(SQL_HANDLE_STMT) failed", hdbc);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT current_setting('application_name'), "
					   "current_setting('client_encoding')", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);

	if (expected == NULL)
	{
		rc = SQLGetData(hstmt, 1, SQL_C_CHAR, value, sizeof(value), &ind);
		CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
		printf("%s: FAILED - accepted, application_name is '%s'\n",
			   label, (char *) value);
		exit(1);
	}

	rc = SQLGetData(hstmt, 2, SQL_C_CHAR, value, sizeof(value), &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	if (strcmp((char *) value, expected) != 0)
	{
		printf("%s: FAILED - expected [%s], got [%s]\n",
			   label, expected, (char *) value);
		exit(1);
	}
	printf("%s: client_encoding is %s\n", label, (char *) value);

	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	SQLDisconnect(hdbc);
	SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
	SQLFreeHandle(SQL_HANDLE_ENV, henv);
	return TRUE;
}

#ifndef WIN32
/* Set the locale; TRUE if it exists and its code set is a Big5 one */
static BOOL
set_big5_locale(const char *locale_name)
{
	if (setlocale(LC_ALL, locale_name) == NULL)
		return FALSE;
	return strncasecmp(nl_langinfo(CODESET), "BIG5", 4) == 0;
}
#endif

int
main(void)
{
	/* the ANSI DSN of the test setup has the Unicode DSN's name plus _ansi */
	if (IsAnsi())
		snprintf(ansi_dsn, sizeof(ansi_dsn), "%s", get_test_dsn());
	else
		snprintf(ansi_dsn, sizeof(ansi_dsn), "%s_ansi", get_test_dsn());

#ifdef WIN32
	printf("Skipped, the locales zh_TW and zh_HK are not installed "
		   "as Big5\n");
	return 0;
#else
	/* PGCLIENTENCODING would override the locale */
	unsetenv("PGCLIENTENCODING");
	/*
	 * The driver takes the client encoding from these when the locale
	 * name has no code set, as zh_TW has. setlocale() is called with
	 * explicit names here, so they are not needed.
	 */
	unsetenv("LC_ALL");
	unsetenv("LC_CTYPE");
	unsetenv("LANG");

	if (!set_big5_locale("zh_HK") || !set_big5_locale("zh_TW"))
	{
		printf("Skipped, the locales zh_TW and zh_HK are not installed "
		   "as Big5\n");
		return 0;
	}

	/*
	 * A value escaped by character: the 0x7d of the character is not
	 * doubled, and the keywords after it are meant to be part of the value.
	 */
	if (!check_connect("zh_TW",
					   "Description={" BIG5_CHAR_WITH_7D ";"
					   "ConnSettings=set application_name to 'injected';x=}",
					   NULL))
	{
		printf("Skipped, there is no ANSI DSN\n");
		return 0;
	}

	/* the code set is BIG5-HKSCS, which libpq doesn't know by that name */
	set_big5_locale("zh_HK");
	check_connect("zh_HK",
				  "Description={" BIG5_CHAR_WITH_7D ";"
				  "ConnSettings=set application_name to 'injected';x=}",
				  NULL);

	set_big5_locale("zh_TW");
	check_connect("zh_TW", "", "SQL_ASCII");

	return 0;
#endif
}

/*
 * Test SQLGetDiagFieldW on a message text that is not valid UTF-8, in a
 * single-byte locale.
 *
 * The driver keeps at most 4095 bytes of a message, which cuts a longer
 * one in the middle of a multibyte character. SQLGetDiagFieldW then
 * converts the text as locale text instead, and a single-byte locale
 * accepts every byte. Where wchar_t is wider than SQLWCHAR, that
 * conversion must not write through a NULL DiagInfoPtr, and must
 * terminate a string that fills the buffer.
 *
 * The test needs an ISO-8859-1 locale. When none is installed, it builds
 * one with localedef in a directory of its own and points LOCPATH at it.
 * It is skipped for the ANSI driver, on Windows, and when it cannot get
 * such a locale.
 */
#include <locale.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"
#include <sqlucode.h>

#ifndef	WIN32
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

/* the name of the locale that the test builds when none is installed */
#define BUILT_LOCALE	"en_US.ISO-8859-1"

static char locale_dir[64] = "";

static void
ascii_to_wchar(SQLWCHAR *dst, const char *src)
{
	while (*src)
		*dst++ = (SQLWCHAR) (unsigned char) *src++;
	*dst = 0;
}

static const char *
retcode_str(SQLRETURN rc)
{
	switch (rc)
	{
		case SQL_SUCCESS:
			return "SQL_SUCCESS";
		case SQL_SUCCESS_WITH_INFO:
			return "SQL_SUCCESS_WITH_INFO";
		case SQL_NO_DATA:
			return "SQL_NO_DATA";
		case SQL_ERROR:
			return "SQL_ERROR";
		default:
			return "unexpected return code";
	}
}

/* Whether the current LC_CTYPE takes every byte as one character */
static int
is_single_byte_locale(void)
{
	wchar_t		wc;

	return 1 == MB_CUR_MAX && 1 == mbtowc(&wc, "\xe4", 1);
}

/* Remove the directory path and what it holds */
static void
remove_tree(const char *path)
{
	DIR		   *dir;
	struct dirent *ent;
	struct stat st;
	char		sub[512];

	if (NULL != (dir = opendir(path)))
	{
		while (NULL != (ent = readdir(dir)))
		{
			if (0 == strcmp(ent->d_name, ".") ||
				0 == strcmp(ent->d_name, ".."))
				continue;
			snprintf(sub, sizeof(sub), "%s/%s", path, ent->d_name);
			if (0 == lstat(sub, &st) && S_ISDIR(st.st_mode))
				remove_tree(sub);
			else
				unlink(sub);
		}
		closedir(dir);
	}
	rmdir(path);
}

/* Switch to a locale in which every byte is a character */
static int
set_single_byte_locale(void)
{
	static const char *const names[] = {
		"en_US.ISO8859-1", "de_DE.ISO8859-1", "fr_FR.ISO8859-1",
		"en_US.iso88591", "de_DE.iso88591", "fr_FR.iso88591"
	};
	char		dir[] = "/tmp/psqlodbc_locale_XXXXXX";
	char		cmd[256];
	size_t		i;

	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
	{
		if (NULL != setlocale(LC_CTYPE, names[i]) &&
			is_single_byte_locale())
			return 1;
	}

	/*
	 * mkdtemp() creates a new directory, so remove_built_locale() never
	 * removes files that the test did not create.
	 */
	if (NULL == mkdtemp(dir))
	{
		setlocale(LC_CTYPE, "C");
		return 0;
	}
	strcpy(locale_dir, dir);
	snprintf(cmd, sizeof(cmd),
			 "localedef -i en_US -f ISO-8859-1 %s/" BUILT_LOCALE
			 " >/dev/null 2>&1", locale_dir);
	if (0 == system(cmd) &&
		0 == setenv("LOCPATH", locale_dir, 1) &&
		NULL != setlocale(LC_CTYPE, BUILT_LOCALE) &&
		is_single_byte_locale())
		return 1;
	setlocale(LC_CTYPE, "C");
	return 0;
}

/*
 * Remove the locale that the test built. By then the C library has
 * loaded the parts of the locale that it needs.
 */
static void
remove_built_locale(void)
{
	if (locale_dir[0])
		remove_tree(locale_dir);
}
#endif /* !WIN32 */

int main(int argc, char **argv)
{
#ifdef	WIN32
	printf("Skipped, the test needs the Unicode driver and an ISO-8859-1"
		   " locale\n");
	return 0;
#else
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		dsn[1024];
	SQLWCHAR	wdsn[1024];
	SQLWCHAR	wquery[2100];
	SQLWCHAR   *wp;
	int			i;
	SQLWCHAR	msg[2048 + 1];
	SQLSMALLINT	len;
	char	   *envvar;
	int			have_locale;

	have_locale = !IsAnsi() && set_single_byte_locale();
	remove_built_locale();
	if (!have_locale)
	{
		printf("Skipped, the test needs the Unicode driver and an"
			   " ISO-8859-1 locale\n");
		return 0;
	}

	/*
	 * Connect with SQLDriverConnectW, as a Unicode application does, so
	 * that the driver manager calls the driver's Unicode entry points.
	 */
	envvar = getenv("COMMON_CONNECTION_STRING_FOR_REGRESSION_TEST");
	if (envvar != NULL && envvar[0] != '\0')
		snprintf(dsn, sizeof(dsn), "DSN=%s;%s", get_test_dsn(), envvar);
	else
		snprintf(dsn, sizeof(dsn), "DSN=%s;", get_test_dsn());
	ascii_to_wchar(wdsn, dsn);

	SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env);
	SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, (void *) SQL_OV_ODBC3, 0);
	SQLAllocHandle(SQL_HANDLE_DBC, env, &conn);
	rc = SQLDriverConnectW(conn, NULL, wdsn, SQL_NTS, NULL, 0, NULL,
						   SQL_DRIVER_COMPLETE);
	if (SQL_SUCCEEDED(rc))
		printf("connected\n");
	else
	{
		print_diag("SQLDriverConnectW failed.", SQL_HANDLE_DBC, conn);
		exit(1);
	}

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("failed to allocate stmt handle", SQL_HANDLE_DBC, conn);
		exit(1);
	}

	/*
	 * An error message of 2000 three-byte characters (U+4E2D). After
	 * "ERROR: " the 4095 bytes that the driver keeps end with the first
	 * two bytes of a character. The literal comes from the client, so
	 * that a database that is not UTF-8 (SQL_ASCII) passes the bytes
	 * through as they are.
	 */
	ascii_to_wchar(wquery, "DO $$BEGIN RAISE EXCEPTION '");
	for (wp = wquery; *wp; wp++)
		;
	for (i = 0; i < 2000; i++)
		*wp++ = 0x4e2d;
	ascii_to_wchar(wp, "'; END$$");
	rc = SQLExecDirectW(hstmt, wquery, SQL_NTS);
	printf("SQLExecDirectW: %s\n", retcode_str(rc));

	/* Only the length is asked for; each byte counts as one character */
	len = -1;
	rc = SQLGetDiagFieldW(SQL_HANDLE_STMT, hstmt, 1, SQL_DIAG_MESSAGE_TEXT,
						  NULL, 4096, &len);
	printf("SQLGetDiagFieldW(NULL, 4096): %s, StringLength %d\n",
		   retcode_str(rc), len);

	/* A buffer that the message fills must be terminated as well */
	for (i = 0; i < sizeof(msg) / sizeof(msg[0]); i++)
		msg[i] = 'x';
	len = -1;
	rc = SQLGetDiagFieldW(SQL_HANDLE_STMT, hstmt, 1, SQL_DIAG_MESSAGE_TEXT,
						  msg, 4096, &len);
	for (i = 0; i < 2048 && msg[i] != 0; i++)
		;
	printf("SQLGetDiagFieldW(4096): %s, StringLength %d, %s\n",
		   retcode_str(rc), len,
		   i < 2048 ? "terminated" : "not terminated");

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_STMT_RESULT(rc, "SQLEndTran failed", hstmt);

	rc = SQLFreeStmt(hstmt, SQL_DROP);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	test_disconnect();

	return 0;
#endif /* WIN32 */
}

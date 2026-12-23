/*
 * Test that the driver's debug log does not hold any byte from past
 * the end of an application buffer.
 *
 * A buffer the application passes with its length does not need a
 * terminator. An output buffer holds what the application left in it. A
 * parameter with an explicit length ends where the length says. With
 * Debug=1 the test passes six such buffers, each followed in its struct
 * by a marker string that the driver is never given. At the end the test
 * reads its own log file and reports whether the markers are in it. The
 * ANSI driver does not take SQL_C_WCHAR buffers, so two of them are
 * passed to the Unicode driver only.
 *
 * The log file is found in the default log directory, /tmp, by the user
 * name and process ID in its name. On Windows the default directory and
 * the name differ, so the test is skipped there.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#ifndef WIN32
#include <dirent.h>
#include <pwd.h>
#include <unistd.h>
#endif

#define UUID_MARKER "MARKER-AFTER-UUID-BUFFER"
#define CHAR_MARKER "MARKER-AFTER-CHAR-BUFFER"
#define WCHAR_MARKER "MARKER-AFTER-WCHAR-BUFFER"
#define PARAMETER_MARKER "MARKER-AFTER-PARAMETER"
#define STMT_DIAG_MARKER "MARKER-AFTER-STMT-DIAG-BUFFER"
#define CONN_DIAG_MARKER "MARKER-AFTER-CONN-DIAG-BUFFER"

#ifndef WIN32
static HSTMT hstmt = SQL_NULL_HSTMT;

static void
execute_and_fetch(const char *query)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) query, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
}

static void
close_cursor(void)
{
	SQLRETURN	rc;

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

/* A uuid fetched as text into a buffer that holds other bytes */
static void
get_uuid_as_text(void)
{
	SQLRETURN	rc;
	SQLLEN		ind;
	struct
	{
		char		value[40];	/* a uuid as text needs 37 bytes */
		char		marker[32];
	}			buf = {"", UUID_MARKER};

	memset(buf.value, '#', sizeof(buf.value));

	execute_and_fetch("SELECT '00000000-0000-0000-0000-00000000000a'::uuid");
	rc = SQLGetData(hstmt, 1, SQL_C_CHAR, buf.value, sizeof(buf.value), &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	printf("uuid = %s\n", buf.value);
	close_cursor();
}

/*
 * After a partial read, a buffer length of 0 asks how much is left. The
 * driver does not store a byte in such a buffer, not even a terminator.
 */
static void
get_remaining_length(SQLSMALLINT ctype, const char *ctype_name,
					 const char *marker)
{
	SQLRETURN	rc;
	SQLLEN		ind;
	SQLWCHAR	first_part[2];
	struct
	{
		char		value[8];
		char		marker[32];
	}			buf;

	memset(buf.value, '#', sizeof(buf.value));
	strcpy(buf.marker, marker);

	/* room for one character and the terminator */
	execute_and_fetch("SELECT 'abc'::text");
	rc = SQLGetData(hstmt, 1, ctype, first_part,
					SQL_C_CHAR == ctype ? 2 : sizeof(first_part), &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	rc = SQLGetData(hstmt, 1, ctype, buf.value, 0, &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	printf("%s bytes left = %d\n", ctype_name, (int) ind);
	close_cursor();
}

/*
 * A SQL_C_WCHAR parameter with its length in bytes. The characters do not
 * have a zero byte in either half. The query counts bytes: 3 for each of
 * the 4 characters in UTF-8. A SQL_ASCII database counts bytes in
 * length() too, and the output must not depend on the database encoding.
 */
static void
bind_counted_wide_parameter(void)
{
	SQLRETURN	rc;
	SQLLEN		len;
	struct
	{
		SQLWCHAR	text[4];
		char		marker[32];
	}			buf = {{0x65e5, 0x672c, 0x8a9e, 0x6587}, PARAMETER_MARKER};

	len = sizeof(buf.text);
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WVARCHAR,
						  4, 0, buf.text, sizeof(buf.text), &len);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT octet_length(?)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	close_cursor();
	rc = SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

/*
 * A diagnostic message buffer of length 0. The driver does not store a
 * byte in it, not even a terminator.
 */
static void
get_diag_without_room(SQLSMALLINT htype, SQLHANDLE handle,
					  const char *what, const char *marker)
{
	SQLRETURN	rc;
	SQLCHAR		sqlstate[6];
	SQLINTEGER	nativeerror;
	SQLSMALLINT	textlen;
	struct
	{
		char		value[8];
		char		marker[32];
	}			buf;

	memset(buf.value, '#', sizeof(buf.value));
	strcpy(buf.marker, marker);

	rc = SQLGetDiagRec(htype, handle, 1, sqlstate, &nativeerror,
					   (SQLCHAR *) buf.value, 0, &textlen);
	printf("%s diagnostic record without room: %s\n", what,
		   SQL_SUCCEEDED(rc) ? "returned" : "not returned");
}

/*
 * Read all of the debug log files of this process into one buffer.
 * Return NULL when the function does not find one.
 */
static char *
read_own_logs(int *nfiles)
{
	char		suffix[256];
	struct passwd *pw = getpwuid(getuid());
	DIR		   *dir;
	struct dirent *ent;
	char	   *all = NULL;
	size_t		alllen = 0;

	*nfiles = 0;
	snprintf(suffix, sizeof(suffix), "%s%u.log",
			 pw ? pw->pw_name : "", (unsigned) getpid());
	if (NULL == (dir = opendir("/tmp")))
		return NULL;
	while (NULL != (ent = readdir(dir)))
	{
		size_t		nlen = strlen(ent->d_name);
		size_t		slen = strlen(suffix);
		char		path[1024];
		FILE	   *f;
		char		buf[4096];
		size_t		n;

		if (strncmp(ent->d_name, "mylog_", 6) != 0 ||
			nlen < slen || strcmp(ent->d_name + nlen - slen, suffix) != 0)
			continue;
		snprintf(path, sizeof(path), "/tmp/%s", ent->d_name);
		if (NULL == (f = fopen(path, "r")))
			continue;
		(*nfiles)++;
		while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		{
			char	   *grown = realloc(all, alllen + n + 1);

			if (!grown)
				break;
			all = grown;
			memcpy(all + alllen, buf, n);
			alllen += n;
			all[alllen] = '\0';
		}
		fclose(f);
		/* the files are this test's own */
		unlink(path);
	}
	closedir(dir);
	return all;
}
#endif

int
main(int argc, char **argv)
{
#ifdef WIN32
	printf("Skipped, the test reads the log from /tmp\n");
	return 0;
#else
	SQLRETURN	rc;
	char	   *logs;
	int			nfiles;

	/*
	 * The Unicode driver logs a SQL_C_WCHAR parameter where it converts
	 * the parameter to UTF-8. With another client encoding the driver
	 * converts the parameter to the current locale first, and the
	 * statement fails if that conversion fails.
	 */
	if (IsAnsi())
		test_connect_ext("Debug=1");
	else
		test_connect_ext("Debug=1;"
						 "ConnSettings=SET client_encoding TO 'UTF8'");
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	get_uuid_as_text();
	get_remaining_length(SQL_C_CHAR, "SQL_C_CHAR", CHAR_MARKER);
	if (IsAnsi())
		printf("SQL_C_WCHAR buffers skipped for the ANSI driver\n");
	else
	{
		get_remaining_length(SQL_C_WCHAR, "SQL_C_WCHAR", WCHAR_MARKER);
		bind_counted_wide_parameter();
	}

	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT 1/0", SQL_NTS);
	printf("SELECT 1/0 %s\n", SQL_SUCCEEDED(rc) ? "succeeded" : "failed");
	get_diag_without_room(SQL_HANDLE_STMT, hstmt, "statement",
						  STMT_DIAG_MARKER);
	close_cursor();

	{
		SQLINTEGER	value;

		/* an attribute that does not exist */
		rc = SQLGetConnectAttr(conn, 99999, &value, sizeof(value), NULL);
		printf("SQLGetConnectAttr %s\n",
			   SQL_SUCCEEDED(rc) ? "succeeded" : "failed");
		get_diag_without_room(SQL_HANDLE_DBC, conn, "connection",
							  CONN_DIAG_MARKER);
	}

	/* closing the connection writes out and closes the log */
	test_disconnect();

	logs = read_own_logs(&nfiles);
	if (!logs || nfiles == 0)
	{
		printf("the log of this process was not found in /tmp\n");
		return 1;
	}
	printf("found the log\n");
	printf("what follows the uuid buffer: %s\n",
		   strstr(logs, UUID_MARKER) ? "IN THE LOG" : "not in the log");
	printf("what follows the zero-length SQL_C_CHAR buffer: %s\n",
		   strstr(logs, CHAR_MARKER) ? "IN THE LOG" : "not in the log");
	printf("what follows the zero-length SQL_C_WCHAR buffer: %s\n",
		   strstr(logs, WCHAR_MARKER) ? "IN THE LOG" : "not in the log");
	printf("what follows the wide parameter: %s\n",
		   strstr(logs, PARAMETER_MARKER) ? "IN THE LOG" : "not in the log");
	printf("what follows the statement diagnostic buffer: %s\n",
		   strstr(logs, STMT_DIAG_MARKER) ? "IN THE LOG" : "not in the log");
	printf("what follows the connection diagnostic buffer: %s\n",
		   strstr(logs, CONN_DIAG_MARKER) ? "IN THE LOG" : "not in the log");
	free(logs);
	return 0;
#endif
}

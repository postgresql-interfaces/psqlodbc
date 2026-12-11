/*
 * Test that the connection string SQLDriverConnect returns reads back as
 * the settings of the connection it was made for, when one of the plain
 * values in it contains ';' or starts with '{'.
 *
 * Database, Servername, Port, UID and ExtraSysTablePrefixes are written
 * in braces, with '}' doubled, when the value contains a ';' or starts
 * with a '{'. Written as it is, a ';' would end the value when the string
 * is used to connect again, and the rest would be read as further
 * keywords. The user name is taken from libpq when the application gives
 * none, so a role named "u;SERVER=other;UID=" that logs in through
 * pqopt={user=...} would send the next connect, password included, to
 * another server. When a connection string is read, the braces around
 * one of these values are removed (see docs/config.html).
 *
 * The test cannot count on logging in as a role with such a name, so the
 * value with a ';' is given as ExtraSysTablePrefixes, which takes any text
 * and has no effect on connecting. It carries a pqopt attribute, and
 * application_name tells whether that took effect.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static SQLHENV	henv = SQL_NULL_HENV;
static SQLHDBC	hdbc = SQL_NULL_HDBC;

/* Connect with connstr, and return the completed string in out */
static BOOL
driver_connect(const char *connstr, char *out, SQLSMALLINT outsize)
{
	SQLRETURN	rc;

	rc = SQLAllocHandle(SQL_HANDLE_DBC, henv, &hdbc);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLAllocHandle(SQL_HANDLE_DBC) failed",
				   SQL_HANDLE_ENV, henv);
		exit(1);
	}
	out[0] = '\0';
	rc = SQLDriverConnect(hdbc, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  (SQLCHAR *) out, outsize, NULL,
						  SQL_DRIVER_NOPROMPT);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("rejected", SQL_HANDLE_DBC, hdbc);
		SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
		return FALSE;
	}
	return TRUE;
}

static void
disconnect(void)
{
	SQLDisconnect(hdbc);
	SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
}

static void
get_info(SQLUSMALLINT infotype, char *buf, SQLSMALLINT bufsize)
{
	SQLRETURN	rc;

	rc = SQLGetInfo(hdbc, infotype, buf, bufsize, NULL);
	CHECK_CONN_RESULT(rc, "SQLGetInfo failed", hdbc);
}

static void
print_application_name(void)
{
	SQLRETURN	rc;
	SQLHSTMT	hstmt = SQL_NULL_HSTMT;
	SQLCHAR		appname[256];
	SQLLEN		ind = 0;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, hdbc, &hstmt);
	CHECK_CONN_RESULT(rc, "SQLAllocHandle(SQL_HANDLE_STMT) failed", hdbc);

	rc = SQLExecDirect(hstmt,
					   (SQLCHAR *) "SELECT current_setting('application_name')",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);

	rc = SQLGetData(hstmt, 1, SQL_C_CHAR, appname, sizeof(appname), &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);

	printf("application_name=[%s]\n", (char *) appname);

	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/*
 * Print ExtraSysTablePrefixes as a completed connection string has it:
 * the text up to the keyword that follows it.
 */
static void
print_prefixes(const char *connstr)
{
	const char *value, *end = NULL;

	if (NULL != (value = strstr(connstr, ";ExtraSysTablePrefixes=")))
	{
		value += strlen(";ExtraSysTablePrefixes=");
		end = strstr(value, ";LFConversion=");
	}
	if (NULL == end)
		printf("no ExtraSysTablePrefixes\n");
	else
		printf("ExtraSysTablePrefixes=%.*s\n", (int) (end - value), value);
}

/*
 * Connect with the attribute, then connect again with the string that
 * the first connection returned.
 */
static void
reconnect(const char *label, const char *attribute)
{
	char		connstr[1024];
	char		completed[4096], again[4096];

	snprintf(connstr, sizeof(connstr), "DSN=%s;%s", get_test_dsn(), attribute);

	printf("%s: ", label);
	if (!driver_connect(connstr, completed, sizeof(completed)))
		return;
	disconnect();
	print_prefixes(completed);

	printf("%s, connecting again: ", label);
	if (!driver_connect(completed, again, sizeof(again)))
		return;
	print_application_name();
	disconnect();
	if (strcmp(completed, again) != 0)
		printf("the completed connection string has changed\n");
}

/* Is the setting in the completed connection string? */
static const char *
has_setting(const char *connstr, const char *keyword, const char *value)
{
	char		setting[600];

	snprintf(setting, sizeof(setting), ";%s=%s;", keyword, value);
	return NULL != strstr(connstr, setting) ? "yes" : "no";
}

int
main(void)
{
	SQLRETURN	rc;
	char		connstr[1024];
	char		completed[4096];
	char		user[256], database[256];
	char		braced_user[256], braced_database[256];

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

	/* Who and where the DSN connects */
	snprintf(connstr, sizeof(connstr), "DSN=%s", get_test_dsn());
	if (!driver_connect(connstr, completed, sizeof(completed)))
		exit(1);
	get_info(SQL_USER_NAME, user, sizeof(user));
	get_info(SQL_DATABASE_NAME, database, sizeof(database));
	disconnect();

	/* Braces around a plain value are not a part of it */
	snprintf(connstr, sizeof(connstr), "DSN=%s;UID={%s};Database={%s}",
			 get_test_dsn(), user, database);
	printf("UID and Database in braces: ");
	if (driver_connect(connstr, completed, sizeof(completed)))
	{
		get_info(SQL_USER_NAME, braced_user, sizeof(braced_user));
		get_info(SQL_DATABASE_NAME, braced_database, sizeof(braced_database));
		disconnect();
		printf("connected, same user %s, same database %s\n",
			   strcmp(user, braced_user) == 0 ? "yes" : "no",
			   strcmp(database, braced_database) == 0 ? "yes" : "no");
		/* and a value that needs no braces is written without them */
		printf("written back without braces: UID %s, DATABASE %s\n",
			   has_setting(completed, "UID", user),
			   has_setting(completed, "DATABASE", database));
	}

	/* The value is dd_;pqopt={application_name=injected} */
	reconnect("value with a semicolon",
			  "ExtraSysTablePrefixes={dd_;pqopt={application_name=injected}}}");

	/* The value is {dd_};pqopt={application_name=injected} */
	reconnect("value that starts with a braced part",
			  "ExtraSysTablePrefixes={{dd_}};"
			  "pqopt={application_name=injected}}}");

	/* The value is {dd_ */
	reconnect("value that starts with an opening brace",
			  "ExtraSysTablePrefixes={{dd_}");

	/* A value with neither is written as it is */
	reconnect("value with a closing brace", "ExtraSysTablePrefixes=dd_}");

	SQLFreeHandle(SQL_HANDLE_ENV, henv);
	return 0;
}

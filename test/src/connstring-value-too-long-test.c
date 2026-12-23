/*
 * Test that a data source name, server, port, database or user name which
 * does not fit in the driver's fixed-size connection settings is refused.
 *
 * The driver keeps at most 255 bytes of each of these. copy_setting()
 * cuts a longer value, and the cut value can name another host. An
 * application can build the server name from a part it was given and a
 * part of its own, such as "<tenant>.db.internal". A long first part
 * leaves the second part out of the cut value, and 255 digits can be an
 * IP address. The driver must not connect with a cut value, even when it
 * is the user name passed to SQLConnect. A later value for the same
 * keyword replaces one that is too long.
 *
 * Each case prints whether the driver, and not the server, refused the
 * value. A value that fits is passed on. Whether the connection then
 * succeeds depends on the server, so the test does not print that.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static SQLHENV henv = SQL_NULL_HENV;

static void
print_outcome(const char *label, SQLRETURN rc, SQLHDBC hdbc)
{
	SQLCHAR		sqlstate[6];
	SQLCHAR		message[1000];
	SQLINTEGER	nativeerror;
	SQLSMALLINT	textlen;
	const char *p;

	if (SQL_SUCCEEDED(rc))
	{
		printf("%s: passed on\n", label);
		SQLDisconnect(hdbc);
		return;
	}
	message[0] = '\0';
	SQLGetDiagRec(SQL_HANDLE_DBC, hdbc, 1, sqlstate, &nativeerror,
				  message, sizeof(message), &textlen);
	/* the driver manager may put its own prefix in front */
	if (NULL != (p = strstr((char *) message, "The value of ")) &&
		NULL != strstr(p, " is too long"))
		printf("%s: refused: %s: %s\n", label, (char *) sqlstate, p);
	else
		printf("%s: passed on\n", label);
}

/* fill is repeated until the value is len bytes long */
static char *
make_value(const char *start, char fill, size_t len)
{
	char	   *value = malloc(len + 1);
	size_t		startlen = strlen(start);

	if (value == NULL || startlen > len)
	{
		fprintf(stderr, "could not build a value of %u bytes\n",
				(unsigned) len);
		exit(1);
	}
	memcpy(value, start, startlen);
	memset(value + startlen, fill, len - startlen);
	value[len] = '\0';
	return value;
}

static void
try_driver_connect(const char *label, const char *connstr)
{
	SQLRETURN	rc;
	SQLHDBC		hdbc = SQL_NULL_HDBC;

	rc = SQLAllocHandle(SQL_HANDLE_DBC, henv, &hdbc);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLAllocHandle(SQL_HANDLE_DBC) failed",
				   SQL_HANDLE_ENV, henv);
		exit(1);
	}
	rc = SQLDriverConnect(hdbc, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
	print_outcome(label, rc, hdbc);
	SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
}

/* DSN=<test DSN>;<keyword>=<value> */
static void
try_setting(const char *label, const char *keyword, const char *value)
{
	char		connstr[1024];

	snprintf(connstr, sizeof(connstr), "DSN=%s;%s=%s",
			 get_test_dsn(), keyword, value);
	try_driver_connect(label, connstr);
}

/* Tell whether the error of the connection names the socket sock */
static void
try_port_list(const char *label, const char *connstr, const char *sock)
{
	SQLRETURN	rc;
	SQLHDBC		hdbc = SQL_NULL_HDBC;
	SQLCHAR		sqlstate[6];
	SQLCHAR		message[2000];
	SQLINTEGER	nativeerror;
	SQLSMALLINT	textlen;

	rc = SQLAllocHandle(SQL_HANDLE_DBC, henv, &hdbc);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLAllocHandle(SQL_HANDLE_DBC) failed",
				   SQL_HANDLE_ENV, henv);
		exit(1);
	}
	rc = SQLDriverConnect(hdbc, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
	message[0] = '\0';
	if (!SQL_SUCCEEDED(rc))
		SQLGetDiagRec(SQL_HANDLE_DBC, hdbc, 1, sqlstate, &nativeerror,
					  message, sizeof(message), &textlen);
	else
		SQLDisconnect(hdbc);
	printf("%s: %s\n", label, strstr((char *) message, sock) ?
		   "every port tried" : "a port was cut");
	SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
}

static void
try_connect(const char *label, const char *uid)
{
	SQLRETURN	rc;
	SQLHDBC		hdbc = SQL_NULL_HDBC;

	rc = SQLAllocHandle(SQL_HANDLE_DBC, henv, &hdbc);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLAllocHandle(SQL_HANDLE_DBC) failed",
				   SQL_HANDLE_ENV, henv);
		exit(1);
	}
	rc = SQLConnect(hdbc, (SQLCHAR *) get_test_dsn(), SQL_NTS,
					(SQLCHAR *) uid, SQL_NTS, NULL, 0);
	print_outcome(label, rc, hdbc);
	SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	char	   *fits, *toolong;
	char		connstr[1024];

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

	/*
	 * A socket directory rather than a host name, so that a name is not
	 * looked up.
	 */
	fits = make_value("/nonexistent/", 'x', 255);
	toolong = make_value("/nonexistent/", 'x', 256);
	try_setting("Servername of 255 bytes", "Servername", fits);
	try_setting("Servername of 256 bytes", "Servername", toolong);
	try_setting("Server of 256 bytes", "Server", toolong);
	/* the second value replaces the first one */
	snprintf(connstr, sizeof(connstr), "DSN=%s;Servername=%s;Servername=",
			 get_test_dsn(), toolong);
	try_driver_connect("Servername of 256 bytes, then an empty one",
					   connstr);
	free(fits);
	free(toolong);

	fits = make_value("", 'd', 255);
	toolong = make_value("", 'd', 256);
	try_setting("Database of 255 bytes", "Database", fits);
	try_setting("Database of 256 bytes", "Database", toolong);
	free(fits);
	free(toolong);

	fits = make_value("", 'u', 255);
	toolong = make_value("", 'u', 256);
	try_setting("UID of 255 bytes", "UID", fits);
	try_setting("UID of 256 bytes", "UID", toolong);
	try_setting("Username of 256 bytes", "Username", toolong);
	try_connect("SQLConnect user name of 255 bytes", fits);
	try_connect("SQLConnect user name of 256 bytes", toolong);
	free(fits);
	free(toolong);

	/*
	 * A port for each of two hosts. libpq's error names the socket of
	 * each, so it shows the port it tried for the second host.
	 */
	snprintf(connstr, sizeof(connstr),
			 "DSN=%s;Servername=/nonexistent/a,/nonexistent/b;"
			 "Port=5432,15432", get_test_dsn());
	try_port_list("Port of 10 bytes", connstr, ".s.PGSQL.15432\"");
	fits = make_value("5432", ',', 255);
	toolong = make_value("5432", ',', 256);
	try_setting("Port of 255 bytes", "Port", fits);
	try_setting("Port of 256 bytes", "Port", toolong);
	free(fits);
	free(toolong);

#ifndef WIN32
	/*
	 * A data source name that is too long, after a driver keyword, so
	 * that the driver manager loads the driver without looking the data
	 * source up. The driver must refuse the name: cut to 255 bytes, it
	 * can be the name of another data source. The names of the drivers
	 * are the ones odbcini-gen.sh gives them. The Windows test setup
	 * gives them other names, so this case is left out there.
	 */
	toolong = make_value(get_test_dsn(), 'n', 256);
	snprintf(connstr, sizeof(connstr), "Driver=%s;DSN=%s",
			 IsAnsi() ? "PostgreSQL ANSI" : "PostgreSQL Unicode",
			 toolong);
	try_driver_connect("DSN of 256 bytes", connstr);
	snprintf(connstr, sizeof(connstr), "Driver=%s;DSN={%s}",
			 IsAnsi() ? "PostgreSQL ANSI" : "PostgreSQL Unicode",
			 toolong);
	try_driver_connect("DSN of 256 bytes in braces", connstr);
	free(toolong);
#endif

	SQLFreeHandle(SQL_HANDLE_ENV, henv);
	return 0;
}

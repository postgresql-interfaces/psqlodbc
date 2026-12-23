/*
 * Test the SSLmode keyword of a connection string.
 *
 * The driver maps the value to one of the libpq sslmode names before
 * connecting. A request for TLS must stay a request for TLS in every
 * spelling that the connection-string syntax allows (braces, a different
 * case, blanks around the keyword). A value the driver does not understand
 * must make the connection fail. It must not become "disable" without an
 * error.
 *
 * Whether TLS can be negotiated depends on the test server: over a Unix
 * socket libpq never uses it, a server without SSL refuses a mode that
 * requires it, and a server with SSL refuses verify-ca and verify-full
 * without a root certificate. So a connection that succeeds is checked
 * by the mode in the completed connection string, and one that fails
 * must fail in libpq's TLS setup. Both print the same line, so the
 * output does not depend on the server.
 *
 * Without an SSLmode the driver applies its default, disable. That must
 * not take the place of the sslmode of a libpq service, named in pqopt or
 * by PGSERVICE, or of PGSSLMODE: libpq ranks what the driver passes above
 * them. The service and the environment of the test have an sslmode that
 * libpq rejects. The rejection shows whose value libpq used, and the test
 * does not need a server that supports TLS to show it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static void
check_sslmode_keyword(const char *keyword, const char *value,
					  const char *expected)
{
	SQLRETURN	rc;
	SQLHENV		henv = SQL_NULL_HENV;
	SQLHDBC		hdbc = SQL_NULL_HDBC;
	SQLCHAR		outstr[2048];
	SQLSMALLINT	outlen = 0;
	char		connstr[1024];
	char		want[64];
	const char *p;

	snprintf(connstr, sizeof(connstr), "DSN=%s;%s=%s",
			 get_test_dsn(), keyword, value);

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
						  outstr, sizeof(outstr), &outlen,
						  SQL_DRIVER_NOPROMPT);
	if (expected == NULL)
	{
		/* the value must be rejected, not mapped to "disable" */
		if (SQL_SUCCEEDED(rc))
		{
			printf("%s=%s: FAILED - connected with [%s]\n",
				   keyword, value, (char *) outstr);
			exit(1);
		}
		printf("%s=%s: refused, ok\n", keyword, value);
		SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
		SQLFreeHandle(SQL_HANDLE_ENV, henv);
		return;
	}
	if (!SQL_SUCCEEDED(rc))
	{
		SQLCHAR		sqlstate[6], msg[1024];
		SQLINTEGER	nativeerror;
		SQLSMALLINT	msglen;

		/*
		 * A failure in libpq's TLS setup shows that the value did not
		 * become "disable": "SSL was required" from a server without
		 * SSL, or a missing root certificate for verify-ca and
		 * verify-full.
		 */
		if (strcmp(expected, "disable") != 0 &&
			SQL_SUCCEEDED(SQLGetDiagRec(SQL_HANDLE_DBC, hdbc, 1, sqlstate,
										&nativeerror, msg, sizeof(msg), &msglen)) &&
			(strstr((char *) msg, "SSL") != NULL ||
			 strstr((char *) msg, "certificate") != NULL))
		{
			printf("%s=%s: %s, ok\n", keyword, value, expected);
			SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
			SQLFreeHandle(SQL_HANDLE_ENV, henv);
			return;
		}
		print_diag("SQLDriverConnect failed", SQL_HANDLE_DBC, hdbc);
		exit(1);
	}

	snprintf(want, sizeof(want), ";SSLmode=%s;", expected);
	p = strstr((char *) outstr, ";SSLmode=");
	if (p == NULL || strncmp(p, want, strlen(want)) != 0)
	{
		printf("%s=%s: FAILED - expected [%s], got [%s]\n",
			   keyword, value, want, p ? p : "(none)");
		exit(1);
	}
	printf("%s=%s: %s, ok\n", keyword, value, expected);

	SQLDisconnect(hdbc);
	SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
	SQLFreeHandle(SQL_HANDLE_ENV, henv);
}

static void
check_sslmode(const char *value, const char *expected)
{
	check_sslmode_keyword("SSLmode", value, expected);
}

/*
 * Connect with the connection string. Return TRUE when connected, with the
 * completed connection string in outstr, otherwise with the error message
 * there.
 */
static int
try_connect(const char *connstr, char *outstr, size_t outsize)
{
	SQLRETURN	rc;
	SQLHENV		henv = SQL_NULL_HENV;
	SQLHDBC		hdbc = SQL_NULL_HDBC;
	SQLCHAR		sqlstate[6];
	SQLINTEGER	nativeerror;
	SQLSMALLINT	len = 0;
	int			connected;

	outstr[0] = '\0';
	rc = SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &henv);
	if (!SQL_SUCCEEDED(rc))
	{
		fprintf(stderr, "SQLAllocHandle(SQL_HANDLE_ENV) failed\n");
		exit(1);
	}
	SQLSetEnvAttr(henv, SQL_ATTR_ODBC_VERSION, (SQLPOINTER) SQL_OV_ODBC3, 0);
	rc = SQLAllocHandle(SQL_HANDLE_DBC, henv, &hdbc);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("SQLAllocHandle(SQL_HANDLE_DBC) failed",
				   SQL_HANDLE_ENV, henv);
		exit(1);
	}

	rc = SQLDriverConnect(hdbc, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  (SQLCHAR *) outstr, (SQLSMALLINT) outsize, &len,
						  SQL_DRIVER_NOPROMPT);
	connected = SQL_SUCCEEDED(rc);
	if (connected)
		SQLDisconnect(hdbc);
	else
		SQLGetDiagRec(SQL_HANDLE_DBC, hdbc, 1, sqlstate, &nativeerror,
					  (SQLCHAR *) outstr, (SQLSMALLINT) outsize, &len);
	SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
	SQLFreeHandle(SQL_HANDLE_ENV, henv);
	return connected;
}

/*
 * The sslmode of the service or of PGSSLMODE must reach libpq. libpq then
 * rejects it, and the error message has "sslmode" in it.
 */
static void
check_libpq_sslmode_used(const char *label, const char *connstr,
						 const char *source)
{
	char		outstr[2048];

	if (try_connect(connstr, outstr, sizeof(outstr)))
		printf("%s: FAILED - connected with [%s]\n", label, outstr);
	else if (strstr(outstr, "sslmode") == NULL)
		printf("%s: FAILED - %s\n", label, outstr);
	else
		printf("%s: the sslmode of the %s, ok\n", label, source);
}

/* Set an environment variable, or remove it with an empty value. */
static void
set_env(const char *name, const char *value)
{
#ifdef WIN32
	_putenv_s(name, value);
#else
	if (value[0])
		setenv(name, value, 1);
	else
		unsetenv(name);
#endif
}

static void
check_service_sslmode(void)
{
	const char *servicefile = "results/sslmode-test.service";
	FILE	   *f;
	char		connstr[4096];
	char		outstr[2048];

	if (NULL == (f = fopen(servicefile, "w")))
	{
		fprintf(stderr, "could not create %s\n", servicefile);
		exit(1);
	}
	fprintf(f, "[sslmode_test]\nsslmode=bogus\n");
	fclose(f);
	set_env("PGSERVICEFILE", servicefile);

	/*
	 * An empty SSLmode is one that is not set. It is given here in case
	 * the DSN has one.
	 */
	snprintf(connstr, sizeof(connstr),
			 "DSN=%s;SSLmode=;pqopt={service=sslmode_test}", get_test_dsn());
	check_libpq_sslmode_used("service, no SSLmode", connstr, "service");

	/* an SSLmode that is set does rank above the service */
	snprintf(connstr, sizeof(connstr),
			 "DSN=%s;SSLmode=disable;pqopt={service=sslmode_test}",
			 get_test_dsn());
	if (try_connect(connstr, outstr, sizeof(outstr)))
		printf("service, SSLmode=disable: disable, ok\n");
	else
		printf("service, SSLmode=disable: FAILED - %s\n", outstr);

	/*
	 * The completed connection string of a connection without SSLmode
	 * must not carry the default as if it had been set.
	 */
	snprintf(connstr, sizeof(connstr), "DSN=%s;SSLmode=", get_test_dsn());
	if (!try_connect(connstr, outstr, sizeof(outstr)))
		printf("no SSLmode: FAILED - %s\n", outstr);
	else
	{
		snprintf(connstr, sizeof(connstr),
				 "%s;pqopt={service=sslmode_test}", outstr);
		check_libpq_sslmode_used("service, completed connection string",
								 connstr, "service");
	}

	/* a service named by the environment rather than by pqopt */
	set_env("PGSERVICE", "sslmode_test");
	snprintf(connstr, sizeof(connstr), "DSN=%s;SSLmode=", get_test_dsn());
	check_libpq_sslmode_used("PGSERVICE, no SSLmode", connstr, "service");
	set_env("PGSERVICE", "");

	set_env("PGSERVICEFILE", "");
	remove(servicefile);
}

/*
 * Without an SSLmode the driver must not replace the sslmode that libpq
 * takes from PGSSLMODE. An SSLmode that is set ranks above PGSSLMODE.
 */
static void
check_environment_sslmode(void)
{
	char		connstr[1024];
	char		outstr[2048];

	set_env("PGSSLMODE", "bogus");
	snprintf(connstr, sizeof(connstr), "DSN=%s;SSLmode=", get_test_dsn());
	check_libpq_sslmode_used("PGSSLMODE, no SSLmode", connstr, "environment");

	snprintf(connstr, sizeof(connstr), "DSN=%s;SSLmode=disable",
			 get_test_dsn());
	if (try_connect(connstr, outstr, sizeof(outstr)))
		printf("PGSSLMODE, SSLmode=disable: disable, ok\n");
	else
		printf("PGSSLMODE, SSLmode=disable: FAILED - %s\n", outstr);
	set_env("PGSSLMODE", "");
}

int
main(void)
{
	/* the plain names and the driver's own abbreviations */
	check_sslmode("require", "require");
	check_sslmode("verify-ca", "verify-ca");
	check_sslmode("verify-full", "verify-full");
	check_sslmode("vf", "verify-full");
	check_sslmode("disable", "disable");

	/* braces may enclose any connection-string value */
	check_sslmode("{require}", "require");
	check_sslmode("{verify-full}", "verify-full");

	/* the keyword is case-insensitive, so is the value */
	check_sslmode("Require", "require");
	check_sslmode("VERIFY-CA", "verify-ca");
	check_sslmode("Verify-Full", "verify-full");

	/* an unknown value is left to libpq, which rejects it */
	check_sslmode("bogus", NULL);
	check_sslmode("yes", NULL);

	/* blanks around the keyword are not a part of it */
	check_sslmode_keyword(" SSLmode", "verify-full", "verify-full");
	check_sslmode_keyword("SSLmode ", "verify-full", "verify-full");
	check_sslmode_keyword(" CA ", "require", "require");
	check_sslmode_keyword(" SSLmode", "bogus", NULL);

	/* without an SSLmode, libpq uses the sslmode of a service or PGSSLMODE */
	check_service_sslmode();
	check_environment_sslmode();

	return 0;
}

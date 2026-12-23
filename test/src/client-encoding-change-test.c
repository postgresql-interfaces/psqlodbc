/*
 * Test that the driver follows a change of the session's client_encoding.
 *
 * The driver puts parameter values and catalog function arguments into
 * SQL text itself, and has to find the ends of the characters the way the
 * server will. The encoding the session had at connection time is not
 * necessarily the one it has when a query is sent: SET, RESET, DISCARD
 * ALL, set_config() and a rollback all change it. If the driver kept
 * scanning in the old one, a byte that is half a character for one side
 * would be a backslash for the other, and with standard_conforming_strings
 * off the rest of the value would be read as SQL.
 *
 * GBK is a client-only encoding, so this needs the ANSI driver and a
 * database the server can convert it to. The test creates a UTF8 database
 * and is skipped where there is no ANSI DSN, the server refuses to
 * create the database, or it refuses standard_conforming_strings off.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define UTF8_DB		"psqlodbc_encoding_change"

/* One GBK character whose second byte is a backslash, and a quote */
#define GBK_VALUE	"\x81\\' OR 1=1 LIMIT 1 --"
/*
 * One UTF8 character, a backslash and a quote. Read as GBK, the last byte
 * of the character and the backslash are one character.
 */
#define UTF8_VALUE	"\xe4\xb8\xad\\' OR 1=1 LIMIT 1 --"

static char ansi_dsn[256];

/* Run sql on a connection to the default test database */
static BOOL
exec_on_default_db(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	test_disconnect();
	return SQL_SUCCEEDED(rc);
}

/*
 * Connect through the ANSI DSN with connparams.
 * Return FALSE if the DSN does not exist.
 */
static BOOL
connect_ansi(const char *connparams)
{
	SQLRETURN	rc;
	SQLCHAR		sqlstate[6] = "";
	char		connstr[1024];

	snprintf(connstr, sizeof(connstr), "DSN=%s;%s", ansi_dsn, connparams);
	SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env);
	SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER) SQL_OV_ODBC3, 0);
	SQLAllocHandle(SQL_HANDLE_DBC, env, &conn);
	rc = SQLDriverConnect(conn, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
	if (SQL_SUCCEEDED(rc))
	{
		printf("connected\n");
		return TRUE;
	}
	SQLGetDiagRec(SQL_HANDLE_DBC, conn, 1, sqlstate, NULL, NULL, 0, NULL);
	if (strcmp((char *) sqlstate, "IM002") != 0)
	{
		print_diag("SQLDriverConnect failed", SQL_HANDLE_DBC, conn);
		exit(1);
	}
	SQLFreeHandle(SQL_HANDLE_DBC, conn);
	SQLFreeHandle(SQL_HANDLE_ENV, env);
	return FALSE;
}

/* Run a statement the application sends as it is */
static void
exec(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, (char *) sql, hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/*
 * Set the client_encoding with a statement that has a parameter, which
 * the driver sends apart from the statement if it can.
 */
static void
set_config_client_encoding(const char *encoding)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLLEN		len = SQL_NTS;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
						  20, 0, (SQLPOINTER) encoding, 0, &len);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT set_config('client_encoding', ?, false)",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "set_config failed", hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/* Print the number of rows in the result, or the error */
static void
print_row_count(const char *label, HSTMT hstmt, SQLRETURN rc)
{
	int			rows = 0;

	if (!SQL_SUCCEEDED(rc))
	{
		print_diag((char *) label, SQL_HANDLE_STMT, hstmt);
		return;
	}
	while (SQL_SUCCEEDED(SQLFetch(hstmt)))
		rows++;
	printf("%s: %d rows\n", label, rows);
}

/*
 * Bind value to a comparison that is true for no row. The parameter is
 * put into the statement by the driver, for which a static cursor is
 * enough whatever the prepare and fetch settings are.
 */
static void
check_parameter(const char *label, const char *value)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLLEN		len = SQL_NTS;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
						  100, 0, (SQLPOINTER) value, 0, &len);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT g FROM generate_series(1, 3) g"
					   " WHERE g::text = ?",
					   SQL_NTS);
	print_row_count(label, hstmt, rc);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/*
 * Pass value as the name of a table that does not exist: to SQLTables,
 * which takes it as a pattern, and to SQLPrimaryKeys, which takes it as
 * an identifier.
 */
static void
check_table_name(const char *label, const char *value)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		sublabel[100];

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLTables(hstmt, NULL, 0, (SQLCHAR *) "public", SQL_NTS,
				   (SQLCHAR *) value, SQL_NTS, NULL, 0);
	snprintf(sublabel, sizeof(sublabel), "%s pattern", label);
	print_row_count(sublabel, hstmt, rc);
	SQLFreeStmt(hstmt, SQL_CLOSE);

	rc = SQLPrimaryKeys(hstmt, NULL, 0, (SQLCHAR *) "public", SQL_NTS,
						(SQLCHAR *) value, SQL_NTS);
	snprintf(sublabel, sizeof(sublabel), "%s identifier", label);
	print_row_count(sublabel, hstmt, rc);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	int			scs_off_allowed;

	/* the ANSI DSN of the test setup has the Unicode DSN's name plus _ansi */
	if (IsAnsi())
		snprintf(ansi_dsn, sizeof(ansi_dsn), "%s", get_test_dsn());
	else
		snprintf(ansi_dsn, sizeof(ansi_dsn), "%s_ansi", get_test_dsn());

	if (!connect_ansi(""))
	{
		printf("Skipped, there is no ANSI DSN\n");
		return 0;
	}
	scs_off_allowed = server_version_lt(conn, 19, 0);
	test_disconnect();

	exec_on_default_db("DROP DATABASE IF EXISTS " UTF8_DB);
	if (!exec_on_default_db("CREATE DATABASE " UTF8_DB " ENCODING 'UTF8' "
							"LC_COLLATE 'C' LC_CTYPE 'C' TEMPLATE template0"))
	{
		printf("Skipped, the server can't create a UTF8 database\n");
		return 0;
	}

	/*
	 * The values of this test end their literal early only when
	 * standard_conforming_strings is off. A server that refuses that
	 * setting, as PostgreSQL 19 does, reads each value as one literal, so
	 * the test is skipped there. The test decides from the server's
	 * version whether to skip (see scs_off_allowed). It does not send the
	 * SET to a server that refuses it.
	 */
	if (!scs_off_allowed)
	{
		printf("Skipped, the server refuses "
			   "standard_conforming_strings off\n");
		return 0;
	}

	/*
	 * A session that starts as GBK. The application changes it to UTF8,
	 * and then it is reset, as a connection pool does between its users.
	 * Were the values scanned in the wrong encoding, the comparisons would
	 * be true for a row.
	 */
	connect_ansi("Database=" UTF8_DB ";"
				 "ConnSettings=set client_encoding to 'GBK'");
	exec("SET standard_conforming_strings TO off");
	check_parameter("GBK at connection time, parameter", GBK_VALUE);
	check_table_name("GBK at connection time, table name", GBK_VALUE);

	exec("SET client_encoding TO 'UTF8'");
	check_parameter("UTF8 after SET, parameter", UTF8_VALUE);
	check_table_name("UTF8 after SET, table name", UTF8_VALUE);

	exec("SET client_encoding TO 'GBK'");
	exec("DISCARD ALL");
	exec("SET standard_conforming_strings TO off");
	check_parameter("UTF8 after DISCARD ALL, parameter", UTF8_VALUE);
	check_table_name("UTF8 after DISCARD ALL, table name", UTF8_VALUE);
	test_disconnect();

	/* A session that starts as UTF8 and is changed in several ways */
	connect_ansi("Database=" UTF8_DB ";UseServerSidePrepare=1;"
				 "ConnSettings=set client_encoding to 'UTF8'");
	exec("SET standard_conforming_strings TO off");
	check_parameter("UTF8 at connection time, parameter", UTF8_VALUE);

	exec("SET client_encoding TO 'GBK'");
	check_parameter("GBK after SET, parameter", GBK_VALUE);
	check_table_name("GBK after SET, table name", GBK_VALUE);

	exec("RESET client_encoding");
	check_parameter("UTF8 after RESET, parameter", UTF8_VALUE);

	set_config_client_encoding("GBK");
	check_parameter("GBK after set_config(), parameter", GBK_VALUE);

	/*
	 * a rollback takes the session back to the encoding it had when the
	 * transaction started
	 */
	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);
	exec("SET client_encoding TO 'UTF8'");
	check_parameter("UTF8 in a transaction, parameter", UTF8_VALUE);
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	check_parameter("GBK after rollback, parameter", GBK_VALUE);
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);

	test_disconnect();
	exec_on_default_db("DROP DATABASE " UTF8_DB);
	return 0;
}

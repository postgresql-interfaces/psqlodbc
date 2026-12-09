/*
 * Test @@identity on a table that another session dropped and created
 * again, after this connection cached the columns of the dropped one.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static HDBC	other_conn = SQL_NULL_HDBC;
static HSTMT	other_stmt = SQL_NULL_HSTMT;

static void
exec_direct(HSTMT hstmt, char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, sql, hstmt);
}

static void
connect_another_session(void)
{
	SQLRETURN	rc;
	char		connstr[256];

	rc = SQLAllocHandle(SQL_HANDLE_DBC, env, &other_conn);
	CHECK_CONN_RESULT(rc, "failed to allocate dbc handle", conn);
	snprintf(connstr, sizeof(connstr), "DSN=%s", get_test_dsn());
	rc = SQLDriverConnect(other_conn, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
	CHECK_CONN_RESULT(rc, "SQLDriverConnect failed", other_conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, other_conn, &other_stmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", other_conn);
}

/*
 * The new table has the name of the old one, and its id comes from
 * another sequence.
 */
static void
recreate_table_from_another_session(char *createsql)
{
	exec_direct(other_stmt, "DROP TABLE IF EXISTS identity_stale");
	exec_direct(other_stmt, createsql);
}

static void
insert_and_print_identity(HSTMT hstmt, char *insertsql)
{
	SQLRETURN	rc;

	exec_direct(hstmt, insertsql);
	exec_direct(hstmt, "SELECT @@IDENTITY AS last_insert");
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();
	connect_another_session();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec_direct(other_stmt, "DROP TABLE IF EXISTS identity_stale");
	exec_direct(other_stmt, "DROP SEQUENCE IF EXISTS identity_stale_a, "
				"identity_stale_b, identity_stale_c");
	exec_direct(other_stmt, "CREATE SEQUENCE identity_stale_a START 100");
	exec_direct(other_stmt, "CREATE SEQUENCE identity_stale_b START 200");
	exec_direct(other_stmt, "CREATE SEQUENCE identity_stale_c START 300");
	recreate_table_from_another_session("CREATE TABLE identity_stale "
		"(id int NOT NULL DEFAULT nextval('identity_stale_a'), t text)");

	/*
	 * Describing the table caches its columns, with the default of id.
	 * The first sequence gets a current value in this session, so that
	 * a driver that uses the cached default prints that value.
	 */
	rc = SQLPrepare(hstmt, (SQLCHAR *) "SELECT * FROM public.identity_stale",
					SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	print_result_meta(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	exec_direct(hstmt, "SELECT nextval('identity_stale_a')");
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/*
	 * This connection sees no DROP TABLE, which would empty its cache.
	 * The id of the new row is the value of the new table's sequence.
	 */
	recreate_table_from_another_session("CREATE TABLE identity_stale "
		"(id int NOT NULL DEFAULT nextval('identity_stale_b'), t text)");
	insert_and_print_identity(hstmt, "INSERT INTO public.identity_stale (t) "
							  "VALUES ('schema-qualified name')");

	/* The same for a name without a schema, which the server resolves. */
	recreate_table_from_another_session("CREATE TABLE identity_stale "
		"(id int NOT NULL DEFAULT nextval('identity_stale_c'), t text)");
	insert_and_print_identity(hstmt, "INSERT INTO identity_stale (t) "
							  "VALUES ('unqualified name')");

	exec_direct(other_stmt, "SELECT * FROM identity_stale");
	print_result(other_stmt);
	rc = SQLFreeStmt(other_stmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", other_stmt);

	exec_direct(other_stmt, "DROP TABLE identity_stale");
	exec_direct(other_stmt, "DROP SEQUENCE identity_stale_a, "
				"identity_stale_b, identity_stale_c");

	SQLFreeHandle(SQL_HANDLE_STMT, other_stmt);
	SQLDisconnect(other_conn);
	SQLFreeHandle(SQL_HANDLE_DBC, other_conn);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
	test_disconnect();

	return 0;
}

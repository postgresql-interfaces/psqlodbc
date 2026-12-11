/*
 * With UseDeclareFetch=1 a SELECT in autocommit mode runs in a transaction
 * of the driver's own, and statements on other handles run inside it. The
 * driver commits it when it closes the last cursor: before the COMMIT that
 * follows another statement, or when the application closes the statement.
 * A cursor is also closed before the COMMIT of SQLEndTran, which may be
 * where the driver finds out that the connection is lost.
 *
 * Each case below writes one row that the server does not commit. The
 * driver must report an error, whatever the UseDeclareFetch setting.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static HSTMT cursor_stmt, write_stmt;

static void
open_connection(char *options)
{
	SQLRETURN	rc;

	test_connect_ext(options);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &cursor_stmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &write_stmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
}

static void
exec_ok(HSTMT hstmt, char *sql)
{
	SQLRETURN	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);

	CHECK_STMT_RESULT(rc, sql, hstmt);
}

static int
fetch_int(HSTMT hstmt, char *sql)
{
	SQLINTEGER	value;
	SQLRETURN	rc;

	exec_ok(hstmt, sql);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_SLONG, &value, 0, NULL);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	return value;
}

/* Open a cursor over both parent rows; both arrive with the first fetch. */
static void
read_parents(void)
{
	SQLRETURN	rc;

	exec_ok(cursor_stmt, "SELECT id FROM lost_commit_parent");
	rc = SQLFetch(cursor_stmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", cursor_stmt);
}

/*
 * Run a SELECT that inserts a child row without a parent and read its
 * result to the end. The deferred foreign key fails at COMMIT: here with
 * UseDeclareFetch=0, and not before the cursor is closed with 1.
 */
static SQLRETURN
select_that_inserts(void)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(cursor_stmt, (SQLCHAR *) "SELECT lost_commit_add(999)",
					   SQL_NTS);
	while (SQL_SUCCEEDED(rc))
		rc = SQLFetch(cursor_stmt);
	return rc;
}

/* Terminate the backend of the connection and wait until it is gone. */
static void
lose_connection(void)
{
	SQLHDBC		conn2;
	HSTMT		hstmt;
	SQLCHAR		dsn[1024];
	SQLRETURN	rc;
	char		sql[100];
	int			pid, i;

	pid = fetch_int(write_stmt, "SELECT pg_backend_pid()");

	snprintf((char *) dsn, sizeof(dsn), "DSN=%s", get_test_dsn());
	SQLAllocHandle(SQL_HANDLE_DBC, env, &conn2);
	rc = SQLDriverConnect(conn2, NULL, dsn, SQL_NTS, NULL, 0, NULL,
						  SQL_DRIVER_NOPROMPT);
	CHECK_CONN_RESULT(rc, "SQLDriverConnect failed", conn2);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn2, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn2);

	snprintf(sql, sizeof(sql), "SELECT pg_terminate_backend(%d)", pid);
	exec_ok(hstmt, sql);
	SQLFreeStmt(hstmt, SQL_CLOSE);
	snprintf(sql, sizeof(sql),
			 "SELECT count(*) FROM pg_stat_activity, pg_sleep(0.1) "
			 "WHERE pid = %d", pid);
	for (i = 0; i < 100 && fetch_int(hstmt, sql) > 0; i++)
		;

	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	SQLDisconnect(conn2);
	SQLFreeHandle(SQL_HANDLE_DBC, conn2);
}

/* Count on a new connection, so that only committed rows are seen. */
static void
print_outcome(const char *testcase, SQLRETURN rc)
{
	test_disconnect();
	open_connection(NULL);
	printf("%s: %s; rows committed: %d\n", testcase,
		   SQL_SUCCEEDED(rc) ? "reported success" : "reported an error",
		   fetch_int(write_stmt, "SELECT count(*) FROM lost_commit_child"));
	test_disconnect();
}

static void
run_tests(char *options)
{
	SQLRETURN	rc;

	/* The COMMIT after a statement on another handle closes the cursor. */
	open_connection(options);
	read_parents();
	rc = SQLExecDirect(write_stmt, (SQLCHAR *)
					   "INSERT INTO lost_commit_child VALUES (999)", SQL_NTS);
	print_outcome("INSERT while a cursor is open", rc);

	/* So does the COMMIT that SQL_AUTOCOMMIT_OFF sends. */
	open_connection(options);
	rc = select_that_inserts();
	if (rc == SQL_NO_DATA)
		rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
							   (SQLPOINTER) SQL_AUTOCOMMIT_OFF,
							   SQL_IS_UINTEGER);
	print_outcome("SQL_AUTOCOMMIT_OFF while a cursor is open", rc);

	/* The application closes the cursor. */
	open_connection(options);
	rc = select_that_inserts();
	if (rc == SQL_NO_DATA)
		rc = SQLCloseCursor(cursor_stmt);
	print_outcome("SQLCloseCursor", rc);

	open_connection(options);
	rc = select_that_inserts();
	if (rc == SQL_NO_DATA)
		rc = SQLFreeStmt(cursor_stmt, SQL_CLOSE);
	print_outcome("SQLFreeStmt(SQL_CLOSE)", rc);

	open_connection(options);
	rc = select_that_inserts();
	if (rc == SQL_NO_DATA)
		rc = SQLMoreResults(cursor_stmt);
	print_outcome("SQLMoreResults", rc == SQL_NO_DATA ? SQL_SUCCESS : rc);

	/* A valid row, but the connection is lost before SQLEndTran. */
	open_connection(options);
	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, SQL_IS_UINTEGER);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);
	read_parents();
	exec_ok(write_stmt, "INSERT INTO lost_commit_child VALUES (1)");
	lose_connection();
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
	print_outcome("SQLEndTran after the connection was lost", rc);
}

int
main(int argc, char **argv)
{
	open_connection(NULL);
	exec_ok(write_stmt,
			"DROP TABLE IF EXISTS lost_commit_child, lost_commit_parent");
	exec_ok(write_stmt, "CREATE TABLE lost_commit_parent (id int PRIMARY KEY)");
	exec_ok(write_stmt, "INSERT INTO lost_commit_parent VALUES (1), (2)");
	exec_ok(write_stmt,
			"CREATE TABLE lost_commit_child (pid int REFERENCES "
			"lost_commit_parent DEFERRABLE INITIALLY DEFERRED)");
	exec_ok(write_stmt,
			"CREATE OR REPLACE FUNCTION lost_commit_add(int) RETURNS int "
			"LANGUAGE sql AS "
			"'INSERT INTO lost_commit_child VALUES ($1) RETURNING pid'");
	test_disconnect();

	run_tests("UseDeclareFetch=0");
	run_tests("UseDeclareFetch=1;Fetch=100");

	open_connection(NULL);
	exec_ok(write_stmt, "DROP TABLE lost_commit_child, lost_commit_parent");
	exec_ok(write_stmt, "DROP FUNCTION lost_commit_add(int)");
	test_disconnect();

	return 0;
}

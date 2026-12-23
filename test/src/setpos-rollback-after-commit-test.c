/*
 * Test that a rollback does not undo a positioned delete that was already
 * committed, with UseDeclareFetch=1.
 *
 * Alice's cursor shows her own notes. She deletes her last note, VACUUM
 * frees its ctid, and Bob's new note takes it. Then a positioned update of
 * Alice's fails at COMMIT. Her deleted note must stay deleted, and Bob's
 * note must neither show up in her cursor nor be deleted through it.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static char			body[100];
static SQLLEN		body_ind;

static void
exec_sql(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;
	SQLSMALLINT	numcols;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLNumResultCols(hstmt, &numcols);
	CHECK_STMT_RESULT(rc, "SQLNumResultCols failed", hstmt);
	if (numcols > 0)
		print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
exec_sql_in_other_session(const char *sql)
{
	SQLRETURN	rc;
	SQLHDBC		other_conn = SQL_NULL_HDBC;
	HSTMT		other_hstmt = SQL_NULL_HSTMT;
	char		connstr[256];

	rc = SQLAllocHandle(SQL_HANDLE_DBC, env, &other_conn);
	CHECK_CONN_RESULT(rc, "failed to allocate conn handle", other_conn);
	snprintf(connstr, sizeof(connstr), "DSN=%s", get_test_dsn());
	rc = SQLDriverConnect(other_conn, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
	CHECK_CONN_RESULT(rc, "SQLDriverConnect failed", other_conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, other_conn, &other_hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", other_conn);
	exec_sql(other_hstmt, sql);
	SQLFreeHandle(SQL_HANDLE_STMT, other_hstmt);
	SQLDisconnect(other_conn);
	SQLFreeHandle(SQL_HANDLE_DBC, other_conn);
}

static void
fetch_last(HSTMT hstmt)
{
	SQLRETURN	rc;

	rc = SQLFetchScroll(hstmt, SQL_FETCH_LAST, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);
	printf("last note: %s\n", body);
}

static void
delete_current(HSTMT hstmt)
{
	SQLRETURN	rc;

	rc = SQLSetPos(hstmt, 1, SQL_DELETE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos DELETE failed", hstmt);
	printf("deleted\n");
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	/* autocommit stays on: each SQLSetPos is its own transaction */
	test_connect_ext("UseDeclareFetch=1");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/*
	 * more rows than Fetch (100), so that the cursor stays open on the
	 * server
	 */
	exec_sql(hstmt, "DROP TABLE IF EXISTS user_notes");
	exec_sql(hstmt, "CREATE TABLE user_notes (owner text, body text, "
			 "UNIQUE (owner, body) DEFERRABLE INITIALLY DEFERRED)");
	exec_sql(hstmt, "INSERT INTO user_notes "
			 "SELECT 'alice', 'note ' || g FROM generate_series(1, 110) g");

	printf("Opening a cursor on Alice's notes\n");
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT body FROM user_notes WHERE owner = 'alice'", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_CHAR, body, sizeof(body), &body_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	printf("\nAlice deletes her last note\n");
	fetch_last(hstmt);
	delete_current(hstmt);

	printf("\nVACUUM frees its ctid, and Bob's new note takes it\n");
	exec_sql_in_other_session("VACUUM user_notes");
	exec_sql_in_other_session("INSERT INTO user_notes "
		"VALUES ('bob', 'bob private note') RETURNING ctid");
	fetch_last(hstmt);

	/*
	 * Alice has a "note 1" too: the deferred unique constraint fails the
	 * COMMIT
	 */
	printf("\nAlice renames her last note to \"note 1\"\n");
	strcpy(body, "note 1");
	body_ind = SQL_NTS;
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	printf("%s\n", SQL_SUCCEEDED(rc) ? "updated" : "not updated");

	printf("\nAlice deletes her last note again\n");
	fetch_last(hstmt);
	delete_current(hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("\nBob's notes\n");
	exec_sql(hstmt, "SELECT ctid, body FROM user_notes WHERE owner = 'bob'");

	test_disconnect();

	return 0;
}

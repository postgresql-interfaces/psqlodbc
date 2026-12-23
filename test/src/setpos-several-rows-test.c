/*
 * SQLSetPos(SQL_DELETE / SQL_UPDATE) is for the row the cursor is on. The
 * driver finds that row by its ctid, and in a view that column can have
 * the same value in several rows. The call fails when the statement
 * changed more than one row. A failed call must not change the table. In
 * autocommit mode the commit that ends the call must not commit the
 * change. In a transaction of the application, the application's commit
 * must not commit it either.
 *
 * With Protocol=7.4-0 the driver does not roll back in a transaction of
 * the application. There the change stays in the transaction until the
 * application rolls back.
 *
 * setpos-several-rows_1.out is the output with UseServerSidePrepare=1.
 * There the UPDATE of SQLSetPos in autocommit mode runs under a savepoint
 * of the call. The driver rolls back to that savepoint, and its message
 * ends with "and was rolled back".
 */
#include <stdio.h>
#include <string.h>

#include "common.h"

static HSTMT hstmt = SQL_NULL_HSTMT;

static void
exec_ok(const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

static void
set_autocommit(BOOL on)
{
	SQLRETURN	rc;

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   on ? (SQLPOINTER) SQL_AUTOCOMMIT_ON
						   : (SQLPOINTER) SQL_AUTOCOMMIT_OFF,
						   SQL_IS_UINTEGER);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);
}

static void
print_table(void)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT id, t FROM severalrows_tab ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

/* Position on the first row of the view and delete or update that row */
static void
setpos_on_first_row(SQLUSMALLINT operation)
{
	SQLRETURN	rc;
	HSTMT		cursor = SQL_NULL_HSTMT;
	SQLINTEGER	id;
	SQLLEN		id_ind, t_ind;
	char		t[20];

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &cursor);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(cursor, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", cursor);
	rc = SQLSetStmtAttr(cursor, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", cursor);
	rc = SQLBindCol(cursor, 1, SQL_C_LONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", cursor);
	rc = SQLBindCol(cursor, 2, SQL_C_CHAR, t, sizeof(t), &t_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", cursor);

	rc = SQLExecDirect(cursor, (SQLCHAR *)
		"SELECT id, t FROM severalrows_view ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", cursor);
	rc = SQLFetchScroll(cursor, SQL_FETCH_FIRST, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", cursor);

	if (SQL_UPDATE == operation)
	{
		id_ind = SQL_IGNORE;
		strcpy(t, "updated");
		t_ind = SQL_NTS;
	}
	rc = SQLSetPos(cursor, 1, operation, SQL_LOCK_NO_CHANGE);
	printf("SQLSetPos(%s) on row %d %s\n",
		   SQL_UPDATE == operation ? "SQL_UPDATE" : "SQL_DELETE", (int) id,
		   SQL_SUCCEEDED(rc) ? "succeeded" : "failed");
	if (!SQL_SUCCEEDED(rc))
		print_diag("diagnostic:", SQL_HANDLE_STMT, cursor);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, cursor);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", cursor);
}

static void
test_setpos(SQLUSMALLINT operation, BOOL autocommit, SQLSMALLINT completion)
{
	SQLRETURN	rc;

	printf("\n%s, autocommit %s\n",
		   SQL_UPDATE == operation ? "SQL_UPDATE" : "SQL_DELETE",
		   autocommit ? "on" : "off");
	exec_ok("TRUNCATE severalrows_tab");
	exec_ok("INSERT INTO severalrows_tab "
			"VALUES (1, 'one'), (2, 'two'), (3, 'three')");
	set_autocommit(autocommit);
	if (!autocommit)
	{
		/* the work that the transaction did before the failed call is kept */
		exec_ok("INSERT INTO severalrows_tab VALUES (4, 'four')");
	}
	setpos_on_first_row(operation);
	if (!autocommit)
	{
		printf("%s\n", SQL_COMMIT == completion ? "commit" : "rollback");
		rc = SQLEndTran(SQL_HANDLE_DBC, conn, completion);
		CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	}
	set_autocommit(TRUE);
	print_table();
}

static void
connect_and_create(char *extraparams)
{
	SQLRETURN	rc;

	test_connect_ext(extraparams);

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec_ok("CREATE TEMPORARY TABLE severalrows_tab "
			"(id int4 PRIMARY KEY, t text)");
	/* every row of the view has the ctid of the table's first row */
	exec_ok("CREATE TEMPORARY VIEW severalrows_view AS "
			"SELECT id, t, '(0,1)'::tid AS ctid FROM severalrows_tab");
}

int
main(int argc, char **argv)
{
	/*
	 * Statement-level rollback is the default. The test sets it
	 * explicitly because "make installcheck-all" also runs the tests with
	 * Protocol=7.4-1. With that setting the failed call rolls back the
	 * whole transaction, and the fourth row with it.
	 */
	printf("-- Protocol=7.4-2\n");
	connect_and_create("Protocol=7.4-2");
	test_setpos(SQL_DELETE, TRUE, SQL_COMMIT);
	test_setpos(SQL_UPDATE, TRUE, SQL_COMMIT);
	test_setpos(SQL_DELETE, FALSE, SQL_COMMIT);
	test_setpos(SQL_UPDATE, FALSE, SQL_COMMIT);
	test_disconnect();

	/*
	 * In autocommit mode the call began the transaction and aborts it.
	 * In the application's transaction the change stays until the
	 * application rolls back.
	 */
	printf("\n-- Protocol=7.4-0\n");
	connect_and_create("Protocol=7.4-0");
	test_setpos(SQL_DELETE, TRUE, SQL_COMMIT);
	test_setpos(SQL_UPDATE, TRUE, SQL_COMMIT);
	test_setpos(SQL_DELETE, FALSE, SQL_ROLLBACK);
	test_disconnect();

	return 0;
}

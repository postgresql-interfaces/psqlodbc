/*
 * Test going back to the first rowset of a keyset-driven cursor with
 * SQL_FETCH_NEXT from before the first row.
 *
 * An editor shows a table in pages of 50 rows through an updatable
 * keyset-driven cursor. The user changes the email of the first row, goes
 * to page 2, saves, and goes back to page 1. The driver caches only a
 * window of the rows of such a cursor, here page 2. It has to load page 1
 * again, not take it from the window. If it takes page 1 from the
 * window, page 1 comes back with all columns NULL. If the save has also
 * failed and the update is rolled back, the driver re-reads the changed
 * row into memory before the start of the row cache.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

#define PAGE_SIZE 50

static void
exec_sql(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

static void
edit_first_email(const char *query, const char *new_email)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLINTEGER	id[PAGE_SIZE];
	SQLLEN		id_ind[PAGE_SIZE];
	char		email[PAGE_SIZE][64];
	SQLLEN		email_ind[PAGE_SIZE];

	printf("%s, new email %s\n", query, new_email);

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_KEYSET_DRIVEN, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE,
						(SQLPOINTER) PAGE_SIZE, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr ROW_ARRAY_SIZE failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *) query, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SELECT failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_LONG, id, 0, id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol id failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, email, sizeof(email[0]), email_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol email failed", hstmt);

	/* page 1: change the first row's email */
	rc = SQLFetchScroll(hstmt, SQL_FETCH_FIRST, 0);
	CHECK_STMT_RESULT(rc, "fetch of page 1 failed", hstmt);
	id_ind[0] = SQL_IGNORE;
	snprintf(email[0], sizeof(email[0]), "%s", new_email);
	email_ind[0] = SQL_NTS;
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos UPDATE failed", hstmt);

	/* page 2 */
	rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
	CHECK_STMT_RESULT(rc, "fetch of page 2 failed", hstmt);

	/* save */
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_COMMIT);
	printf("commit %s\n", SQL_SUCCEEDED(rc) ? "succeeded" : "failed");

	/* back to page 1: ABSOLUTE 0 moves before the first row (SQL_NO_DATA) */
	rc = SQLFetchScroll(hstmt, SQL_FETCH_ABSOLUTE, 0);
	if (rc != SQL_NO_DATA)
		printf("fetch of row 0 returned %d\n", (int) rc);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
	CHECK_STMT_RESULT(rc, "fetch of page 1 after save failed", hstmt);
	printf("first row after going back: ");
	if (id_ind[0] == SQL_NULL_DATA)
		printf("NULL");
	else
		printf("%d", (int) id[0]);
	printf(" %s\n", email_ind[0] == SQL_NULL_DATA ? "NULL" : email[0]);

	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;

	/* so that the lines printed before a crash are not lost */
	setvbuf(stdout, NULL, _IONBF, 0);

	/* with UseDeclareFetch=1 a keyset-driven cursor becomes a static one */
	test_connect_ext("UseDeclareFetch=0");

	/* an int4 serial key makes the driver cache only a window of the rows */
	exec_sql("CREATE TEMPORARY TABLE contacts ("
			 "id serial PRIMARY KEY, "
			 "email text UNIQUE DEFERRABLE INITIALLY DEFERRED)");
	exec_sql("INSERT INTO contacts (email) "
			 "SELECT 'user' || g || '@example.com' "
			 "FROM generate_series(1, 300) g");

	/*
	 * For a table with an inheritance child the driver also caches only a
	 * window of the rows. It re-reads those rows by another code path.
	 */
	exec_sql("CREATE TEMPORARY TABLE people ("
			 "id int PRIMARY KEY, "
			 "email text UNIQUE DEFERRABLE INITIALLY DEFERRED)");
	exec_sql("CREATE TEMPORARY TABLE employees () INHERITS (people)");
	exec_sql("INSERT INTO people "
			 "SELECT g, 'user' || g || '@example.com' "
			 "FROM generate_series(1, 300) g");

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr AUTOCOMMIT failed", conn);

	/*
	 * Row 7 already has user7@example.com, so the deferred UNIQUE constraint
	 * makes the COMMIT fail and the update is rolled back.
	 */
	edit_first_email("SELECT id, email FROM contacts", "user7@example.com");
	edit_first_email("SELECT id, email FROM contacts", "someone@example.com");
	edit_first_email("SELECT id, email FROM people", "user7@example.com");
	edit_first_email("SELECT id, email FROM people", "someone@example.com");

	test_disconnect();

	return 0;
}

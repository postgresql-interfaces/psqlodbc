/*
 * Test that U&"...", an identifier with Unicode escapes, is taken for one
 * identifier, and its prefix not for a table or column named u.
 *
 * The driver doesn't decode the escapes, so a cursor that names its table
 * or a column that way is read-only, and @@IDENTITY is NULL after an
 * INSERT into such a table.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

/*
 * Fetch the first row of the query through an updatable cursor and set
 * its note.
 */
static void
update_first_row(char *query)
{
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		note[64];
	SQLLEN		indNote;
	int			rc;

	printf("\nOpening a cursor for update on: %s\n", query);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, note, sizeof(note), &indNote);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *) query, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	printf("fetched note '%s'\n", note);

	strcpy(note, "changed");
	indNote = SQL_NTS;
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	if (SQL_SUCCEEDED(rc))
		printf("SQLSetPos UPDATE succeeded\n");
	else
		print_diag("SQLSetPos UPDATE failed", SQL_HANDLE_STMT, hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
}

/* Run a statement and, if it is a query, print its result. */
static void
exec_sql(char *sql, int is_query)
{
	HSTMT		hstmt = SQL_NULL_HSTMT;
	int			rc;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	if (is_query)
		print_result(hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
}

int main(int argc, char **argv)
{
	test_connect();

	/*
	 * Two tables with the same columns: "items" and "u". A statement on
	 * U&"items" must not be taken for one on "u".
	 */
	printf("Creating test tables items and u\n");
	exec_sql("CREATE TEMPORARY TABLE items(id serial, note text)", 0);
	exec_sql("INSERT INTO items (note) VALUES ('items')", 0);
	exec_sql("CREATE TEMPORARY TABLE u(id serial, note text)", 0);
	exec_sql("INSERT INTO u (note) VALUES ('u'), ('u'), ('u')", 0);

	/* The table, in either case and with an escape */
	update_first_row("SELECT id, note FROM U&\"items\" ORDER BY id");
	update_first_row("SELECT id, note FROM u&\"\\0069tems\" ORDER BY id");
	/* A column */
	update_first_row("SELECT id, U&\"note\" FROM items ORDER BY id");

	printf("\nQuerying items and u\n");
	exec_sql("SELECT 'items', id, note FROM items"
			 " UNION ALL "
			 "SELECT 'u', id, note FROM u ORDER BY 1, 2", 1);

	/* No name is taken from the where clause, so this cursor is updatable */
	update_first_row("SELECT id, note FROM items WHERE U&\"id\" = 1");

	printf("\nQuerying items and u\n");
	exec_sql("SELECT 'items', id, note FROM items"
			 " UNION ALL "
			 "SELECT 'u', id, note FROM u ORDER BY 1, 2", 1);

	/* @@IDENTITY must not be read from the sequence of u */
	printf("\nInserting into U&\"items\"\n");
	exec_sql("INSERT INTO U&\"items\" (note) VALUES ('inserted')", 0);
	exec_sql("SELECT @@IDENTITY", 1);

	/* Clean up */
	test_disconnect();

	return 0;
}

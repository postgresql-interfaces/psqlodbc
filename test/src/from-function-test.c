/*
 * Test that a cursor is not updatable when its FROM clause calls a
 * function, however the call is written: with a schema, in double quotes,
 * in ROWS FROM, with a column alias list or WITH ORDINALITY behind it,
 * alone or in front of a table.
 *
 * The statement parser must not take schema.function(...),
 * "function"(...) or ROWS FROM (...) for a table, and a comma behind a ')'
 * or a qualified name must end the FROM item. Otherwise SQLSetPos writes
 * to a table named like the function, if there is one, at the ctid of the
 * row it fetched from the other table.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static void
exec_sql(char *sql)
{
	HSTMT		hstmt = SQL_NULL_HSTMT;
	int			rc;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, sql, hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/*
 * Fetch the first row of the statement through a cursor opened for update
 * and try to store new_note in it.
 */
static void
edit_note(char *sql, char *new_note)
{
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLINTEGER	id;
	char		note[100];
	SQLLEN		indId, indNote;
	int			rc;

	printf("\n%s\n", sql);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_LONG, &id, 0, &indId);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, note, sizeof(note), &indNote);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	printf("fetched %d: %s\n", (int) id, note);

	strcpy(note, new_note);
	indNote = SQL_NTS;
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	if (SQL_SUCCEEDED(rc))
		printf("SQLSetPos UPDATE succeeded\n");
	else
		printf("SQLSetPos UPDATE refused\n");
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

static void
print_tables(void)
{
	HSTMT		hstmt = SQL_NULL_HSTMT;
	int			rc;

	printf("\nThe tables\n");
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT 'items', id, note FROM from_function.items"
					   " UNION ALL "
					   "SELECT 'discount', id, note FROM from_function.discount"
					   " UNION ALL "
					   "SELECT 'item_rows', id, note"
					   " FROM from_function.item_rows"
					   " UNION ALL "
					   "SELECT 'rows', id, note FROM from_function.rows"
					   " ORDER BY 1", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

int main(int argc, char **argv)
{
	/* Each of these has a function in its FROM clause */
	static char *with_function[] = {
		/* a function with its schema, and the comma behind its ')' */
		"SELECT id, note FROM from_function.discount(1), from_function.items",
		"SELECT id, note FROM from_function.discount (1), items i",
		/* a function in double quotes */
		"SELECT id, note FROM \"discount\"(1), items",
		"SELECT id, note FROM from_function.\"discount\"(1), items",
		/* the comma behind a column alias list, WITH ORDINALITY, ROWS FROM */
		"SELECT id, note FROM from_function.discount(1) AS d (percent), items",
		"SELECT id, note FROM from_function.discount(1) WITH ORDINALITY, items",
		"SELECT id, note FROM ROWS FROM (discount(1)) AS d, items",
		/* a function alone, which returns a column named ctid */
		"SELECT id, note FROM from_function.item_rows()",
		"SELECT id, note FROM \"item_rows\"()",
		"SELECT id, note FROM ROWS FROM (item_rows()) AS r",
		/* the comma behind a table with its schema */
		"SELECT id, note FROM from_function.items, from_function.discount(1)",
	};
	int			i;

	test_connect();

	/*
	 * The table items, two functions, and a table named like each function
	 * and like the keyword ROWS, with the columns of the select list. The
	 * first row of each table has the same ctid.
	 */
	exec_sql("DROP SCHEMA IF EXISTS from_function CASCADE");
	exec_sql("CREATE SCHEMA from_function");
	exec_sql("SET search_path TO from_function, public");
	exec_sql("CREATE TABLE items (id int PRIMARY KEY, note text)");
	exec_sql("INSERT INTO items VALUES (1, 'item')");
	exec_sql("CREATE FUNCTION discount(int) RETURNS TABLE (percent int)"
			 " LANGUAGE sql AS 'SELECT $1 * 5'");
	exec_sql("CREATE FUNCTION item_rows()"
			 " RETURNS TABLE (id int, note text, ctid tid) LANGUAGE sql"
			 " AS 'SELECT id, note, ctid FROM from_function.items'");
	exec_sql("CREATE TABLE discount (id int, note text)");
	exec_sql("INSERT INTO discount"
			 " VALUES (1, 'table named like the function discount')");
	exec_sql("CREATE TABLE item_rows (id int, note text)");
	exec_sql("INSERT INTO item_rows"
			 " VALUES (1, 'table named like the function item_rows')");
	exec_sql("CREATE TABLE rows (id int, note text)");
	exec_sql("INSERT INTO rows VALUES (1, 'table named rows')");

	for (i = 0;
		 i < (int) (sizeof(with_function) / sizeof(with_function[0])); i++)
		edit_note(with_function[i], "changed through a function");
	print_tables();

	/* A table alone is updatable, with its schema or in double quotes too */
	edit_note("SELECT id, note FROM from_function.items", "changed once");
	edit_note("SELECT id, note FROM \"items\" i", "changed twice");
	print_tables();

	exec_sql("DROP SCHEMA from_function CASCADE");
	test_disconnect();
	return 0;
}

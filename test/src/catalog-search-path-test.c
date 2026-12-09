/*
 * Test that the catalog functions and updatable cursors call none of the
 * operators and functions below when a schema on the search path has
 * them for the exact argument types.
 *
 * The server searches pg_catalog first, but that only decides between
 * candidates with the same argument types. When pg_catalog has no
 * operator or function for exactly the argument types of a call, one in
 * another schema on the path that has them is the better match and is
 * called instead, with the rights of the user who calls the catalog
 * function. Whoever may create objects in such a schema can plant it:
 *
 *	relname like 'x'			pg_catalog has ~~(name, text), but not
 *								~~(name, name), and a literal is first taken
 *								to have the type of the other operand
 *	prorettype = 0				pg_catalog has =(oid, oid), not =(oid, int4)
 *	pg_get_indexdef(1, 2, true)	the built-in one takes an oid
 *	array_lower(conkey, 1)		the built-in one takes anyarray
 *	c.oid = 'x'::regclass		pg_catalog has =(oid, oid), not
 *								=(oid, regclass); the statement parser sends
 *								this for an updatable cursor
 *	currtid2('x', '(0,1)')		the built-in one takes text and tid, and two
 *								literals are first taken to be text; a
 *								keyset-driven cursor sends this to read a
 *								row again
 *
 * So the driver's queries must write these as operator(pg_catalog.~~),
 * pg_catalog.array_lower() and so on. This test plants the objects above
 * in the current schema, each of them recording that it was called, calls
 * the catalog functions, reads and refreshes rows through updatable
 * cursors, and prints the record.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static void
exec(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);

	CHECK_STMT_RESULT(rc, (char *) sql, hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

/*
 * Create function planted.<name>(<args>), which records its call as
 * <what> and returns <result>, the answer of the built-in it stands in for.
 */
static void
plant(HSTMT hstmt, const char *name, const char *args, const char *rettype,
	  const char *what, const char *result)
{
	char		sql[512];

	snprintf(sql, sizeof(sql),
			 "CREATE FUNCTION planted.%s(%s) RETURNS %s LANGUAGE sql AS "
			 "$$ INSERT INTO planted.calls VALUES ('%s'); SELECT %s $$",
			 name, args, rettype, what, result);
	exec(hstmt, sql);
}

/*
 * Print the distinct values of two columns of the result of the catalog
 * function whose return code is rc, in the order of the rows.
 */
static void
show(HSTMT hstmt, const char *what, SQLRETURN rc, SQLUSMALLINT col1,
	 SQLUSMALLINT col2)
{
	char		seen[16][160];
	char		v1[64], v2[64], both[160];
	SQLLEN		ind1, ind2;
	int			nseen = 0;
	int			i;

	printf("%s: ", what);
	if (!SQL_SUCCEEDED(rc))
	{
		printf("failed\n");
		print_diag("", SQL_HANDLE_STMT, hstmt);
		SQLFreeStmt(hstmt, SQL_CLOSE);
		return;
	}
	while (SQL_SUCCEEDED(SQLFetch(hstmt)))
	{
		v1[0] = v2[0] = '\0';
		rc = SQLGetData(hstmt, col1, SQL_C_CHAR, v1, sizeof(v1), &ind1);
		CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
		rc = SQLGetData(hstmt, col2, SQL_C_CHAR, v2, sizeof(v2), &ind2);
		CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
		snprintf(both, sizeof(both), "%s / %s",
				 SQL_NULL_DATA == ind1 ? "NULL" : v1,
				 SQL_NULL_DATA == ind2 ? "NULL" : v2);
		for (i = 0; i < nseen; i++)
			if (strcmp(seen[i], both) == 0)
				break;
		if (i == nseen && nseen < 16)
			strcpy(seen[nseen++], both);
	}
	for (i = 0; i < nseen; i++)
		printf("%s%s", i ? ", " : "", seen[i]);
	printf(nseen ? "\n" : "no rows\n");
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

/*
 * Fetch the first row of the query through a cursor of the given type,
 * opened for update, and refresh it with SQLSetPos.
 */
static void
refresh_first_row(const char *sql, SQLULEN cursor_type)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		note[64];
	SQLLEN		ind;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) cursor_type, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, note, sizeof(note), &ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLSetPos(hstmt, 1, SQL_REFRESH, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos failed", hstmt);
	printf("%s: %s\n", sql, note);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

/* Print which of the planted objects have been called. */
static void
show_calls(HSTMT hstmt)
{
	SQLRETURN	rc;
	char		what[64];
	SQLLEN		ind;
	int			ncalls = 0;

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT DISTINCT what FROM planted.calls ORDER BY what",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "reading planted.calls failed", hstmt);
	printf("planted objects called: ");
	while (SQL_SUCCEEDED(SQLFetch(hstmt)))
	{
		rc = SQLGetData(hstmt, 1, SQL_C_CHAR, what, sizeof(what), &ind);
		CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
		printf("%s%s", ncalls++ ? ", " : "", what);
	}
	printf(ncalls ? "\n" : "none\n");
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLCHAR    *scm = (SQLCHAR *) "planted";
	SQLCHAR    *tab = (SQLCHAR *) "orders";
	SQLCHAR    *col = (SQLCHAR *) "note";
	SQLCHAR    *fn = (SQLCHAR *) "order_count";

	test_connect();
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec(hstmt, "SET client_min_messages = warning");
	exec(hstmt, "DROP SCHEMA IF EXISTS planted CASCADE");
	exec(hstmt, "CREATE SCHEMA planted");
	exec(hstmt, "CREATE TABLE planted.orders (id int4 PRIMARY KEY, note text)");
	/* SQLStatistics asks pg_get_indexdef() for the name of an expression */
	exec(hstmt, "CREATE INDEX orders_note_idx ON planted.orders (lower(note))");
	exec(hstmt, "CREATE TABLE planted.order_lines "
		 "(order_id int4 REFERENCES planted.orders, item text)");
	/* a serial key makes an updatable cursor keyset-driven */
	exec(hstmt, "CREATE TABLE planted.tickets "
		 "(id serial PRIMARY KEY, note text)");
	exec(hstmt, "INSERT INTO planted.tickets (note) VALUES ('open')");
	exec(hstmt, "CREATE FUNCTION planted.order_count(a int4) "
		 "RETURNS int4 LANGUAGE sql AS 'SELECT 1'");

	exec(hstmt, "CREATE TABLE planted.calls (what text)");
	plant(hstmt, "name_like_name", "name, name", "boolean",
		  "~~(name, name)", "$1 OPERATOR(pg_catalog.~~) $2::text");
	exec(hstmt, "CREATE OPERATOR planted.~~ (LEFTARG = name, "
		 "RIGHTARG = name, PROCEDURE = planted.name_like_name)");
	plant(hstmt, "oid_eq_int4", "oid, int4", "boolean",
		  "=(oid, int4)", "$1 OPERATOR(pg_catalog.=) $2::oid");
	exec(hstmt, "CREATE OPERATOR planted.= (LEFTARG = oid, "
		 "RIGHTARG = int4, PROCEDURE = planted.oid_eq_int4)");
	plant(hstmt, "pg_get_indexdef", "int4, int4, boolean", "text",
		  "pg_get_indexdef(int4, int4, boolean)",
		  "pg_catalog.pg_get_indexdef($1::oid, $2, $3)");
	plant(hstmt, "array_lower", "int2[], int4", "int4",
		  "array_lower(int2[], int4)", "pg_catalog.array_lower($1, $2)");
	plant(hstmt, "array_upper", "int2[], int4", "int4",
		  "array_upper(int2[], int4)", "pg_catalog.array_upper($1, $2)");
	plant(hstmt, "oid_eq_regclass", "oid, regclass", "boolean",
		  "=(oid, regclass)", "$1 OPERATOR(pg_catalog.=) $2::oid");
	exec(hstmt, "CREATE OPERATOR planted.= (LEFTARG = oid, "
		 "RIGHTARG = regclass, PROCEDURE = planted.oid_eq_regclass)");
	plant(hstmt, "currtid2", "text, text", "tid",
		  "currtid2(text, text)", "pg_catalog.currtid2($1, $2::tid)");

	exec(hstmt, "SET search_path TO planted");

	/* schema and table of each row */
	rc = SQLTables(hstmt, NULL, 0, scm, SQL_NTS, tab, SQL_NTS,
				   (SQLCHAR *) "TABLE", SQL_NTS);
	show(hstmt, "SQLTables", rc, 2, 3);
	/* table and column */
	rc = SQLColumns(hstmt, NULL, 0, NULL, 0, tab, SQL_NTS, col, SQL_NTS);
	show(hstmt, "SQLColumns", rc, 3, 4);
	rc = SQLColumnPrivileges(hstmt, NULL, 0, scm, SQL_NTS, tab, SQL_NTS,
							 col, SQL_NTS);
	show(hstmt, "SQLColumnPrivileges", rc, 3, 4);
	/* schema and table */
	rc = SQLTablePrivileges(hstmt, NULL, 0, scm, SQL_NTS, tab, SQL_NTS);
	show(hstmt, "SQLTablePrivileges", rc, 2, 3);
	/* table and column */
	rc = SQLPrimaryKeys(hstmt, NULL, 0, NULL, 0, tab, SQL_NTS);
	show(hstmt, "SQLPrimaryKeys", rc, 3, 4);
	/* column and type name */
	rc = SQLSpecialColumns(hstmt, SQL_BEST_ROWID, NULL, 0, NULL, 0,
						   tab, SQL_NTS, SQL_SCOPE_SESSION, SQL_NO_NULLS);
	show(hstmt, "SQLSpecialColumns", rc, 2, 4);
	/* index and column */
	rc = SQLStatistics(hstmt, NULL, 0, NULL, 0, tab, SQL_NTS,
					   SQL_INDEX_ALL, SQL_QUICK);
	show(hstmt, "SQLStatistics", rc, 6, 9);
	/* referenced table and referencing table */
	rc = SQLForeignKeys(hstmt, NULL, 0, NULL, 0, tab, SQL_NTS,
						NULL, 0, NULL, 0, NULL, 0);
	show(hstmt, "SQLForeignKeys", rc, 3, 7);
	/* procedure and procedure type */
	rc = SQLProcedures(hstmt, NULL, 0, scm, SQL_NTS, fn, SQL_NTS);
	show(hstmt, "SQLProcedures", rc, 3, 8);
	/* procedure and parameter */
	rc = SQLProcedureColumns(hstmt, NULL, 0, scm, SQL_NTS, fn, SQL_NTS,
							 NULL, 0);
	show(hstmt, "SQLProcedureColumns", rc, 3, 4);

	/* with SQL_ATTR_METADATA_ID the names are identifiers, not patterns */
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_METADATA_ID,
						(SQLPOINTER) SQL_TRUE, SQL_IS_UINTEGER);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLProcedures(hstmt, NULL, 0, scm, SQL_NTS, fn, SQL_NTS);
	show(hstmt, "SQLProcedures, names as identifiers", rc, 3, 8);

	/* the parser looks the unqualified table up */
	refresh_first_row("SELECT id, note FROM tickets", SQL_CURSOR_STATIC);
	/* the refresh reads the row again with currtid2() */
	refresh_first_row("SELECT id, note FROM tickets",
					  SQL_CURSOR_KEYSET_DRIVEN);

	exec(hstmt, "RESET search_path");
	show_calls(hstmt);

	exec(hstmt, "DROP SCHEMA planted CASCADE");
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	test_disconnect();
	return 0;
}

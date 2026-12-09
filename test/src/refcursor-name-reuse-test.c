/*
 * Test that a refcursor name refused by FetchRefcursors is not used later.
 *
 * With FetchRefcursors=1 the driver takes the cursor name from the server
 * and writes it between double quotes, so it refuses a name containing ".
 * The refused name must not stay on the statement. With UseDeclareFetch=1
 * the next query on the same handle declares its cursor under the
 * statement's cursor name, so a stale name puts server-chosen text into
 * SQL the application did not write, and that query fails.
 *
 * A name too long for the commands it is written into is refused as well.
 * Cut short, it would lose its closing quote, and the next query's own text
 * up to its first double quote would be read as part of the cursor name.
 * The longest name that is kept must also fit the FETCH commands that
 * read more rows later, whose row count can have more digits than the
 * Fetch setting.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLULEN		fetched = 0, total = 0;

	test_connect_ext("UseDeclareFetch=1;FetchRefcursors=1");

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, SQL_IS_UINTEGER);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE OR REPLACE FUNCTION pg_temp.quoted_refcursor()"
		" RETURNS refcursor AS $$"
		" DECLARE x refcursor := 'x';"
		" c refcursor := 'x\"; create temp table refcur_inj (); --';"
		" BEGIN OPEN x FOR SELECT 1; OPEN c FOR SELECT 1; RETURN c; END"
		" $$ LANGUAGE plpgsql", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE FUNCTION failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"{call pg_temp.quoted_refcursor()}", SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		printf("refcursor with a quoted name was fetched\n");
	else
	{
		printf("refcursor with a quoted name was refused\n");
		print_diag("", SQL_HANDLE_STMT, hstmt);
	}
	SQLFreeStmt(hstmt, SQL_CLOSE);

	/* the same handle, a plain query */
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT 'second query'", SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		print_result(hstmt);
	else
		print_diag("second query failed", SQL_HANDLE_STMT, hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT count(*) FROM pg_class"
		" WHERE relname = 'refcur_inj'"
		" AND relpersistence = 't'", SQL_NTS);
	printf("injected tables found:\n");
	if (SQL_SUCCEEDED(rc))
		print_result(hstmt);
	else
		print_diag("count query failed", SQL_HANDLE_STMT, hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);

	/* a name longer than the buffer the next query is built in */
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE OR REPLACE FUNCTION pg_temp.long_refcursor()"
		" RETURNS refcursor AS $$"
		" DECLARE c refcursor := repeat('r', 4100);"
		" BEGIN OPEN c FOR SELECT 1; RETURN c; END"
		" $$ LANGUAGE plpgsql", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE FUNCTION failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"{call pg_temp.long_refcursor()}", SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		printf("refcursor with a long name was fetched\n");
	else
	{
		printf("refcursor with a long name was refused\n");
		print_diag("", SQL_HANDLE_STMT, hstmt);
	}
	SQLFreeStmt(hstmt, SQL_CLOSE);

	/* the same handle, a plain query */
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT 'third query'", SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		print_result(hstmt);
	else
		print_diag("third query failed", SQL_HANDLE_STMT, hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);

	/*
	 * The longest name kept at Fetch=100, with a row array of 10000 rows.
	 * The 350 rows take more than one FETCH, and the later ones ask for
	 * 10000 rows.
	 */
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE OR REPLACE FUNCTION pg_temp.longest_refcursor()"
		" RETURNS refcursor AS $$"
		" DECLARE c refcursor := repeat('s', 112);"
		" BEGIN OPEN c FOR SELECT g FROM generate_series(1, 350) g;"
		" RETURN c; END"
		" $$ LANGUAGE plpgsql", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE FUNCTION failed", hstmt);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE,
						(SQLPOINTER) 10000, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROWS_FETCHED_PTR, &fetched, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"{call pg_temp.longest_refcursor()}", SQL_NTS);
	CHECK_STMT_RESULT(rc, "{call pg_temp.longest_refcursor()} failed",
					  hstmt);
	while (SQL_SUCCEEDED(rc = SQLFetch(hstmt)))
		total += fetched;
	if (SQL_NO_DATA == rc)
		printf("rows fetched with a 112-byte refcursor name: %d\n",
			   (int) total);
	else
		print_diag("fetch failed", SQL_HANDLE_STMT, hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}

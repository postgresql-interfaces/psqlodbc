/*
 * Test string constants that go on behind a closing quote.
 *
 * For the server's lexer a string constant does not end at a doubled
 * quote, nor at a quote that is followed by white space with a newline in
 * it and another quote. It goes on there as the kind of constant it began
 * as, so in an escape string E'...' a backslash escapes the next
 * character there too. A driver that takes the second quote for the start
 * of a new, ordinary constant ends it at the next \' and reads the rest of
 * the constant as SQL: it puts a parameter value in place of a '?',
 * rewrites an ODBC escape sequence or looks for the FROM clause there.
 *
 * Each statement has such a constant with a '?', an ODBC escape sequence
 * or the brace that would end one behind a \' in it, followed by one real
 * parameter marker, which is bound to the text P. It is run with the
 * parameter sent separately and with the driver putting the value into the
 * statement. The last statement has the word FROM there and is run as a
 * keyset-driven cursor, for which the driver has to find the FROM clause.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static void
run(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLSMALLINT	nparams;
	char		param[] = "P";
	SQLLEN		ind = SQL_NTS;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	printf("%s\n", sql);
	rc = SQLPrepare(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLNumParams(hstmt, &nparams);
	CHECK_STMT_RESULT(rc, "SQLNumParams failed", hstmt);
	printf("SQLNumParams: %d\n", (int) nparams);

	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
						  20, 0, param, 0, &ind);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLExecute(hstmt);
	if (SQL_SUCCEEDED(rc))
		print_result(hstmt);
	else
		print_diag("SQLExecute failed", SQL_HANDLE_STMT, hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

static void
run_keyset(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLUINTEGER	cursor_type;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CONCURRENCY failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_KEYSET_DRIVEN, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr CURSOR_TYPE failed", hstmt);

	printf("%s\n", sql);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	if (SQL_SUCCEEDED(rc))
	{
		/* the cursor stays keyset-driven only if the FROM clause was found */
		rc = SQLGetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
							(SQLPOINTER) &cursor_type, 0, NULL);
		CHECK_STMT_RESULT(rc, "SQLGetStmtAttr failed", hstmt);
		printf("keyset-driven: %s\n",
			   SQL_CURSOR_KEYSET_DRIVEN == cursor_type ? "yes" : "no");
		print_result(hstmt);
	}
	else
		print_diag("SQLExecDirect failed", SQL_HANDLE_STMT, hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

int
main(int argc, char **argv)
{
	static char *options[] = {
		"UseServerSidePrepare=1",
		"UseServerSidePrepare=0"
	};
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	int			i;

	for (i = 0; i < 2; i++)
	{
		printf("%s\n", options[i]);
		test_connect_ext(options[i]);

		/* a doubled quote ahead of the \' */
		run("SELECT E'it''s \\'?' AS a, ?::text AS b");
		run("SELECT E'it''s \\'{fn ucase(x)}' AS a, ?::text AS b");
		run("SELECT {d E'2001-02-03''\\'}'} AS a, ?::text AS b");
		/* the constant goes on in the next line, behind a comment */
		run("SELECT E'it' -- ?\n '\\'s?' AS a, ?::text AS b");
		run("SELECT E'it'\n'\\'s {fn ucase(x)}' AS a, ?::text AS b");
		run("SELECT {d E'2001-02-03' -- }\n '\\'}'} AS a, ?::text AS b");

		test_disconnect();
	}

	test_connect_ext("UseDeclareFetch=0");
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE keyset_literal (id serial, t text)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO keyset_literal (t) VALUES ('one'), ('two')", SQL_NTS);
	CHECK_STMT_RESULT(rc, "INSERT failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	run_keyset("SELECT id, t, E'it'\n'\\' FROM x WHERE y' AS c "
			   "FROM keyset_literal ORDER BY id");
	test_disconnect();

	return 0;
}

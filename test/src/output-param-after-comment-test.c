/*
 * Test procedure calls that have comments between the parameter markers,
 * while the driver substitutes parameters itself (UseServerSidePrepare=0)
 * and so leaves output parameters out of the statement text, together with
 * the separator next to each of them. That separator must be the one in the
 * statement, not a ',' or '(' at the end of a comment, and the comments
 * must stay as they are. Otherwise the value that follows an output
 * parameter gets commented out up to its first newline, and the rest of it
 * is read as SQL.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static void
call_proc(const char *label, const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		first[100] = "";
	char		second[100] = "";
	SQLLEN		first_ind = 0;
	SQLLEN		second_ind = 0;
	SQLLEN		nts = SQL_NTS;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "SQLAllocHandle failed", conn);

	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_OUTPUT, SQL_C_CHAR, SQL_VARCHAR,
						  100, 0, first, sizeof(first), &first_ind);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLBindParameter(hstmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
						  100, 0, "a", 0, &nts);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLBindParameter(hstmt, 3, SQL_PARAM_OUTPUT, SQL_C_CHAR, SQL_VARCHAR,
						  100, 0, second, sizeof(second), &second_ind);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	/* a value of more than one line, as an end user can enter it */
	rc = SQLBindParameter(hstmt, 4, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
						  100, 0, "line 1\nline 2", 0, &nts);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLBindParameter(hstmt, 5, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
						  100, 0, "c", 0, &nts);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);

	printf("%s: ", label);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		printf("first %s, second %s\n", first, second);
	else
		print_diag("SQLExecDirect failed", SQL_HANDLE_STMT, hstmt);
	fflush(stdout);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

static void
call_procs(char *settings)
{
	printf("\n%s\n", settings);
	test_connect_ext(settings);

	call_proc("no comments",
			  "{call outparam_comment_proc(?, ?, ?, ?, ?)}");
	call_proc("line comments ending in a comma",
			  "{call outparam_comment_proc( -- first,\n"
			  "    ?, ?, -- a,\n"
			  "    ?, ?, -- second, b,\n"
			  "    ?)}");
	call_proc("line comments ending in a parenthesis",
			  "{call outparam_comment_proc( -- first (\n"
			  "    ?, ?, -- a (\n"
			  "    ?, ?, -- second, b (\n"
			  "    ?)}");
	call_proc("line comments",
			  "{call outparam_comment_proc( -- first\n"
			  "    ?, ?, -- a\n"
			  "    ?, ?, -- second, b\n"
			  "    ?)}");
	call_proc("block comments",
			  "{call outparam_comment_proc( /* first, */ ?, ?, /* a, */ ?, ?, "
			  "/* second, b, */ ?)}");
	call_proc("comments ahead of the separators",
			  "{call outparam_comment_proc(?, ? -- first, a\n"
			  "    , ? /* second */ , ?, ?)}");
	call_proc("block comment after the first parameter",
			  "{call outparam_comment_proc(? /* first, */, ?, ?, ?, ?)}");
	call_proc("line comment after the first parameter",
			  "{call outparam_comment_proc(? -- first,\n"
			  "    , ?, ?, ?, ?)}");

	test_disconnect();
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "SQLAllocHandle failed", conn);

	/* returns its arguments, with the newlines made visible */
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "CREATE OR REPLACE FUNCTION outparam_comment_proc("
					   "OUT first text, IN a text, OUT second text, IN b text, "
					   "IN c text) AS $$ "
					   "SELECT a, replace(b, chr(10), '<LF>') || '|' || c "
					   "$$ LANGUAGE SQL",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
	test_disconnect();

	call_procs("UseServerSidePrepare=1");
	call_procs("UseServerSidePrepare=0");

	return 0;
}

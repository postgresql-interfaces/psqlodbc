/*
 * Test that the statement parser steps over the whole delimiter that
 * closes a dollar-quoted literal.
 *
 * A '$' of the closing delimiter that the parser does not step over
 * starts another dollar quote. The text of a later, correctly quoted
 * literal is then parsed as SQL and can replace the table that a
 * positioned delete goes to.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static void
exec(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
query(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int main(int argc, char **argv)
{
	int			rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("failed to allocate stmt handle", SQL_HANDLE_DBC, conn);
		exit(1);
	}

	printf("Creating test tables dq_close.comments and dq_close.accounts\n");
	exec(hstmt, "DROP SCHEMA IF EXISTS dq_close CASCADE");
	exec(hstmt, "CREATE SCHEMA dq_close");
	exec(hstmt, "CREATE TABLE dq_close.comments (author text, body text)");
	exec(hstmt, "CREATE TABLE dq_close.accounts (login text)");
	exec(hstmt, "INSERT INTO dq_close.accounts VALUES ('alice'), ('admin')");
	exec(hstmt, "INSERT INTO dq_close.comments VALUES ('alice', 'hi')");
	/*
	 * The second comment repeats the text that stands between the two
	 * literals of the statement below, and then names the other table.
	 * The padding in front puts the '$' that ends the repeated text 36
	 * bytes into its token. 36 is the byte value of '$', so a parser that
	 * takes that offset for the character steps over this '$' alone.
	 */
	exec(hstmt, "INSERT INTO dq_close.comments VALUES ('mallory', "
		 "'xxxxxxx$ AND body = $ select from . dq_close . accounts ')");

	printf("Opening a cursor on dq_close.comments for update\n");

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT author, body FROM dq_close.comments"
					   " WHERE author = $v$mallory$v$ AND body = "
					   "$v$xxxxxxx$ AND body = $ select from . dq_close"
					   " . accounts $v$",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);

	printf("Deleting the row through the cursor\n");
	rc = SQLSetPos(hstmt, 1, SQL_DELETE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos DELETE failed", hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_READ_ONLY, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_FORWARD_ONLY, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);

	/* The comment must be gone, and the accounts must be untouched */
	printf("\nQuerying dq_close.comments\n");
	query(hstmt, "SELECT author, body FROM dq_close.comments ORDER BY author");

	printf("\nQuerying dq_close.accounts\n");
	query(hstmt, "SELECT login FROM dq_close.accounts ORDER BY login");

	exec(hstmt, "DROP SCHEMA dq_close CASCADE");

	/* Clean up */
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
	test_disconnect();

	return 0;
}

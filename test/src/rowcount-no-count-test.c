/*
 * Test SQLRowCount() after statements that have no row count.
 *
 * The command tag of a statement such as SET carries no count. SQLRowCount()
 * must then set the row count to -1, not return SQL_SUCCESS and leave the
 * variable as it was. The variable is set to a marker before every call, so
 * a call that does not write it shows the marker.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

/* stands for whatever an uninitialised SQLLEN holds */
#define NOT_WRITTEN	((SQLLEN) 12345678)

static void
print_rowcount(HSTMT hstmt, const char *how, const char *sql)
{
	SQLRETURN	rc;
	SQLLEN		rowcount = NOT_WRITTEN;

	rc = SQLRowCount(hstmt, &rowcount);
	printf("%s: %s -> SQLRowCount returned %d, row count: %ld\n",
		   how, sql, rc, (long) rowcount);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int main(int argc, char **argv)
{
	static const char *statements[] = {
		"INSERT INTO rowcount_tab VALUES (1), (2)",
		"UPDATE rowcount_tab SET id = id + 10",
		"SET application_name TO 'rowcount-no-count-test'",
		"RESET application_name",
		"ALTER TABLE rowcount_tab ALTER COLUMN id SET NOT NULL",
		"DELETE FROM rowcount_tab"
	};
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	int			i;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "CREATE TEMPORARY TABLE rowcount_tab (id int)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed while creating temp table",
					  hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/* Each statement executed directly */
	for (i = 0; i < sizeof(statements) / sizeof(statements[0]); i++)
	{
		rc = SQLExecDirect(hstmt, (SQLCHAR *) statements[i], SQL_NTS);
		CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
		print_rowcount(hstmt, "SQLExecDirect", statements[i]);
	}

	/* Each statement prepared, then executed */
	for (i = 0; i < sizeof(statements) / sizeof(statements[0]); i++)
	{
		rc = SQLPrepare(hstmt, (SQLCHAR *) statements[i], SQL_NTS);
		CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
		rc = SQLExecute(hstmt);
		CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
		print_rowcount(hstmt, "SQLExecute", statements[i]);
	}

	/* Clean up */
	test_disconnect();

	return 0;
}

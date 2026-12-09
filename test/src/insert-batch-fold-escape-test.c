/*
 * Test the batch execution of an array of parameters for an INSERT that has
 * the word "values" outside parentheses (here a column name) and its only
 * parentheses in the argument list of an {fn ...} escape.
 *
 * Such a statement has no VALUES tuple that the rows of a batch could fold
 * into. Whether the driver sends one statement per row or one statement per
 * batch, a bound value must reach the server only as a value.
 *
 * Two more statements must not fold either, and fail as they do for one
 * row: one whose escape drops its argument where the tuple would be, and
 * one with an escape after its tuple.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define ROWCNT		2
#define PADDING		150

static void
exec_sql(HSTMT hstmt, char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, sql, hstmt);
}

/* Execute sql for the ROWCNT rows of sensors, and print the outcome */
static void
array_insert(const char *sql, SQLCHAR sensors[][256], SQLLEN *sensorlen)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_PARAMSET_SIZE,
			    (SQLPOINTER) ROWCNT, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr PARAMSET_SIZE failed", hstmt);
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR,
			      SQL_VARCHAR, 256, 0,
			      sensors, 256, sensorlen);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);

	printf("\nexecuting \"%s\" for %d rows\n", sql, ROWCNT);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		printf("succeeded\n");
	else
		print_diag("failed", SQL_HANDLE_STMT, hstmt);

	rc = SQLFreeStmt(hstmt, SQL_DROP);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	HSTMT		harchive = SQL_NULL_HSTMT;
	SQLCHAR		sensors[ROWCNT][256];
	SQLLEN		sensorlen[ROWCNT];
	char		sql[512];
	size_t		len;
	int		i;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec_sql(hstmt, "CREATE TEMPORARY TABLE readings"
			" (id int4, sensor text, values text)");
	exec_sql(hstmt, "CREATE TEMPORARY TABLE archive (id int4, values text)");
	exec_sql(hstmt, "CREATE TEMPORARY TABLE accounts (id int4)");

	/*
	 * A sensor name without a quote, which would end the INSERT and run a
	 * statement of its own if the text of a row were cut short inside the
	 * name. The padding makes the name longer than the statement text in
	 * front of it, and the "--" would turn it into a comment.
	 */
	strcpy((char *) sensors[0], "); DROP TABLE accounts; --");
	len = strlen((char *) sensors[0]);
	memset(sensors[0] + len, 'x', PADDING);
	sensors[0][len + PADDING] = '\0';
	for (i = 0; i < ROWCNT; i++)
	{
		if (i > 0)
			strcpy((char *) sensors[i], (char *) sensors[0]);
		sensorlen[i] = SQL_NTS;
	}

	/* one reading of that sensor, which each row of the array archives */
	snprintf(sql, sizeof(sql),
		 "INSERT INTO readings VALUES (1, lower('%s'), 'reading')",
		 (char *) sensors[0]);
	exec_sql(hstmt, sql);

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &harchive);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(harchive, SQL_ATTR_PARAMSET_SIZE,
			    (SQLPOINTER) ROWCNT, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr PARAMSET_SIZE failed", harchive);
	rc = SQLBindParameter(harchive, 1, SQL_PARAM_INPUT, SQL_C_CHAR,
			      SQL_VARCHAR, sizeof(sensors[0]), 0,
			      sensors, sizeof(sensors[0]), sensorlen);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", harchive);
	exec_sql(harchive, "INSERT INTO archive SELECT id, values FROM readings"
			   " WHERE sensor = {fn LCASE(?)}");
	rc = SQLFreeStmt(harchive, SQL_DROP);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", harchive);

	exec_sql(hstmt, "SELECT id, values FROM archive");
	print_result(hstmt);
	rc = SQLCloseCursor(hstmt);
	CHECK_STMT_RESULT(rc, "SQLCloseCursor failed", hstmt);

	exec_sql(hstmt, "SELECT CASE WHEN to_regclass('accounts') IS NULL"
			" THEN 'accounts is gone' ELSE 'accounts is intact' END");
	print_result(hstmt);
	rc = SQLCloseCursor(hstmt);
	CHECK_STMT_RESULT(rc, "SQLCloseCursor failed", hstmt);

	/* the escape leaves only current_date, without a tuple */
	array_insert("INSERT INTO archive (values) VALUES {fn CURDATE(?)}",
		     sensors, sensorlen);
	/* the text after the tuple belongs to every row */
	array_insert("INSERT INTO archive (values) VALUES (?) {fn NOW()}",
		     sensors, sensorlen);

	exec_sql(hstmt, "SELECT count(*) FROM archive");
	print_result(hstmt);

	rc = SQLFreeStmt(hstmt, SQL_DROP);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	test_disconnect();

	return 0;
}

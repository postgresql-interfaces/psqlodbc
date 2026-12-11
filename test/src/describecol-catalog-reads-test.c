/*
 * Test that describing the columns of a result reads the column list of
 * the underlying table a bounded number of times, not once per column.
 *
 * SQLDescribeCol looks the result columns up in the driver's copy of the
 * table's column list, by attribute number, type and typmod. When a column
 * isn't found, the copy may be stale and the driver reads the list again.
 * A bit(n) column is never found, because its typmod is kept differently
 * in the result and in the column list. The driver reads the list again
 * at most once while it describes a result, not once for every such
 * column.
 *
 * The reads are counted as the scans of pg_attribute that the server
 * attributes to this session while the columns are described.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

/* the test tables have this many columns */
#define NCOLS		100

static void
create_table(HSTMT hstmt, const char *table, const char *type)
{
	SQLRETURN	rc;
	char		sql[128 + NCOLS * 32];
	char	   *p;
	int			i;

	/* CREATE TEMPORARY TABLE <table> (c1 <type>, c2 <type>, ...) */
	p = sql + sprintf(sql, "CREATE TEMPORARY TABLE %s (c1 %s", table, type);
	for (i = 2; i <= NCOLS; i++)
		p += sprintf(p, ", c%d %s", i, type);
	strcpy(p, ")");

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
}

/*
 * The number of scans of pg_attribute that this session has started and
 * not reported yet. The session is in a transaction and reports its
 * counts only when the transaction ends, so the number only grows
 * between two calls.
 */
static long
pg_attribute_scans(HSTMT hstmt)
{
	SQLRETURN	rc;
	char		buf[32];
	SQLLEN		ind;

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT coalesce(seq_scan, 0) + coalesce(idx_scan, 0)"
		" FROM pg_stat_xact_sys_tables"
		" WHERE schemaname = 'pg_catalog' AND relname = 'pg_attribute'",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	return atol(buf);
}

static void
describe_all(HSTMT hstmt, HSTMT hstmt2, const char *table)
{
	SQLRETURN	rc;
	char		sql[64];
	SQLCHAR		name[64];
	SQLSMALLINT	ncols, namelen, type, digits, nullable;
	SQLULEN		size;
	long		scans;
	int			i;

	snprintf(sql, sizeof(sql), "SELECT * FROM %s", table);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLNumResultCols(hstmt, &ncols);
	CHECK_STMT_RESULT(rc, "SQLNumResultCols failed", hstmt);

	/* the first call lets the server look up what the query itself needs */
	pg_attribute_scans(hstmt2);
	scans = pg_attribute_scans(hstmt2);
	for (i = 1; i <= ncols; i++)
	{
		rc = SQLDescribeCol(hstmt, (SQLUSMALLINT) i, name, sizeof(name),
							&namelen, &type, &size, &digits, &nullable);
		CHECK_STMT_RESULT(rc, "SQLDescribeCol failed", hstmt);
	}
	scans = pg_attribute_scans(hstmt2) - scans;

	/*
	 * One read of the column list scans pg_attribute at least once. The
	 * first read, a second one for a possibly stale copy and what else
	 * the server looks up stay far below one scan for every column.
	 */
	if (scans < ncols)
		printf("%s: %d columns described,"
			   " column list not read for every column\n", table, ncols);
	else
		printf("%s: %d columns described with %ld scans of pg_attribute\n",
			   table, ncols, scans);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	HSTMT		hstmt2 = SQL_NULL_HSTMT;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt2);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	create_table(hstmt, "describecol_int_tab", "int");
	create_table(hstmt, "describecol_bit_tab", "bit(8)");
	create_table(hstmt, "describecol_varbit_tab", "varbit(2)");

	/* the scans are counted within one transaction */
	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr AUTOCOMMIT failed", conn);

	describe_all(hstmt, hstmt2, "describecol_int_tab");
	describe_all(hstmt, hstmt2, "describecol_bit_tab");
	describe_all(hstmt, hstmt2, "describecol_varbit_tab");

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt2);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt2);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}

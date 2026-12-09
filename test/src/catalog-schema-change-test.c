/*
 * Test that SQLPrimaryKeys, SQLStatistics and SQLForeignKeys called without
 * a schema name describe the table that the unqualified name means to the
 * server at the time of the call.
 *
 * The current schema changes in ways the driver does not see in the
 * statements it sends: set_config(), SET ROLE with "$user" in search_path,
 * RESET, or a rollback that undoes a SET. Two of them are used here. Two
 * schemas each have a table "accounts" with keys of their own, and the
 * catalog functions must follow the session from one to the other, not
 * answer for the schema that was current at the first call.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

#define PRINT_RESULT_SERIES(hstmt, idarray) \
	print_result_series(hstmt, idarray, \
						sizeof(idarray) / sizeof(idarray[0]), -1, FALSE)

static void
exec_sql(HSTMT hstmt, char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, sql, hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
describe_accounts(HSTMT hstmt)
{
	SQLRETURN	rc;
	SQLSMALLINT	resolved_ids[] = {1, 2};
	/* TABLE_SCHEM, TABLE_NAME, COLUMN_NAME */
	SQLSMALLINT	primarykeys_ids[] = {2, 3, 4};
	/* TABLE_SCHEM, TABLE_NAME, COLUMN_NAME */
	SQLSMALLINT	statistics_ids[] = {2, 3, 9};
	/* FKTABLE_SCHEM, FKTABLE_NAME, FKCOLUMN_NAME */
	SQLSMALLINT	foreignkeys_ids[] = {6, 7, 8};

	printf("accounts in SQL statements:\n");
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT n.nspname, c.relname"
					   " FROM pg_catalog.pg_class c, pg_catalog.pg_namespace n"
					   " WHERE n.oid = c.relnamespace"
					   " AND c.oid = 'accounts'::regclass", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SELECT failed", hstmt);
	PRINT_RESULT_SERIES(hstmt, resolved_ids);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("SQLPrimaryKeys:\n");
	rc = SQLPrimaryKeys(hstmt, NULL, 0, NULL, 0, (SQLCHAR *) "accounts",
						SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrimaryKeys failed", hstmt);
	PRINT_RESULT_SERIES(hstmt, primarykeys_ids);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("SQLStatistics:\n");
	rc = SQLStatistics(hstmt, NULL, 0, NULL, 0, (SQLCHAR *) "accounts", SQL_NTS,
					   SQL_INDEX_UNIQUE, SQL_QUICK);
	CHECK_STMT_RESULT(rc, "SQLStatistics failed", hstmt);
	PRINT_RESULT_SERIES(hstmt, statistics_ids);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("SQLForeignKeys:\n");
	rc = SQLForeignKeys(hstmt, NULL, 0, NULL, 0, NULL, 0,
						NULL, 0, NULL, 0, (SQLCHAR *) "accounts", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLForeignKeys failed", hstmt);
	PRINT_RESULT_SERIES(hstmt, foreignkeys_ids);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	exec_sql(hstmt, "DROP SCHEMA IF EXISTS schemachange_a, schemachange_b"
			 " CASCADE");
	exec_sql(hstmt, "CREATE SCHEMA schemachange_a");
	exec_sql(hstmt, "CREATE SCHEMA schemachange_b");
	exec_sql(hstmt, "CREATE TABLE schemachange_a.accounts (id int PRIMARY KEY,"
			 " status text, parent_id int REFERENCES schemachange_a.accounts)");
	exec_sql(hstmt, "CREATE TABLE schemachange_b.accounts"
			 " (status text PRIMARY KEY,"
			 " id text REFERENCES schemachange_b.accounts)");

	/* The first catalog call is made with schemachange_a as current schema */
	printf("\nset_config() to schemachange_a\n");
	exec_sql(hstmt, "SELECT set_config('search_path', 'schemachange_a',"
					" false)");
	describe_accounts(hstmt);

	printf("\nset_config() to schemachange_b\n");
	exec_sql(hstmt, "SELECT set_config('search_path', 'schemachange_b',"
					" false)");
	describe_accounts(hstmt);

	/* A SET that the rollback of its transaction undoes */
	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);

	printf("\nSET search_path TO schemachange_a in a transaction\n");
	exec_sql(hstmt, "SET search_path TO schemachange_a");
	describe_accounts(hstmt);

	printf("\nrollback, which returns to schemachange_b\n");
	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	describe_accounts(hstmt);

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_ON, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);

	/* Clean up */
	exec_sql(hstmt, "DROP SCHEMA schemachange_a, schemachange_b CASCADE");

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}

/*
 * Test positioned updates and deletes on a table with an inheritance
 * child that is renamed while the cursor is open.
 *
 * The driver addresses a row of a child by the child's name, which it
 * looks up from the row's tableoid. The name found for one row must not
 * be reused for a later one: once the child is renamed, another relation
 * can take its old name, and a view can even have columns called ctid and
 * tableoid that match the key of the row.
 *
 * When another session drops the cursor's table and creates a new one
 * under its name, the row's table is no longer found, and an update or
 * delete of the row must fail with an error that says so.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

static void
exec_sql(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
print_query(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

/* Update and delete a row whose table another session has replaced */
static void
replaced_table(HSTMT hstmt, HSTMT hstmt2)
{
	SQLRETURN	rc;
	SQLHDBC		conn2 = SQL_NULL_HDBC;
	HSTMT		hstmt3 = SQL_NULL_HSTMT;
	SQLINTEGER	id;
	char		t[32];
	SQLLEN		id_ind, t_ind;
	char		dsn[1024];
	const char *envvar;

	exec_sql(hstmt2, "DROP TABLE IF EXISTS inh_rep_parent CASCADE");
	exec_sql(hstmt2, "CREATE TABLE inh_rep_parent"
			 " (id int PRIMARY KEY, t text)");
	exec_sql(hstmt2, "CREATE TABLE inh_rep_child ()"
			 " INHERITS (inh_rep_parent)");
	exec_sql(hstmt2, "INSERT INTO inh_rep_parent VALUES (1, 'p1')");

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, t, sizeof(t), &t_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT id, t FROM inh_rep_parent ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);

	printf("\nReplacing the table of the cursor from another session\n");
	envvar = getenv("COMMON_CONNECTION_STRING_FOR_REGRESSION_TEST");
	snprintf(dsn, sizeof(dsn), "DSN=%s;%s", get_test_dsn(),
			 envvar ? envvar : "");
	rc = SQLAllocHandle(SQL_HANDLE_DBC, env, &conn2);
	CHECK_CONN_RESULT(rc, "SQLAllocHandle failed", conn2);
	rc = SQLDriverConnect(conn2, NULL, (SQLCHAR *) dsn, SQL_NTS,
						  NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
	CHECK_CONN_RESULT(rc, "second SQLDriverConnect failed", conn2);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn2, &hstmt3);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn2);
	exec_sql(hstmt3, "DROP TABLE inh_rep_parent CASCADE");
	exec_sql(hstmt3, "CREATE TABLE inh_rep_parent (id int, t text)");
	exec_sql(hstmt3, "INSERT INTO inh_rep_parent VALUES (1, 'new')");
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt3);
	SQLDisconnect(conn2);
	SQLFreeHandle(SQL_HANDLE_DBC, conn2);

	printf("Updating row 1 through the cursor\n");
	id_ind = SQL_IGNORE;
	strcpy(t, "p1 updated");
	t_ind = SQL_NTS;
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	if (SQL_SUCCEEDED(rc))
		printf("updated\n");
	else
		print_diag("SQLSetPos UPDATE failed", SQL_HANDLE_STMT, hstmt);
	printf("Deleting row 1 through the cursor\n");
	rc = SQLSetPos(hstmt, 1, SQL_DELETE, SQL_LOCK_NO_CHANGE);
	if (SQL_SUCCEEDED(rc))
		printf("deleted\n");
	else
		print_diag("SQLSetPos DELETE failed", SQL_HANDLE_STMT, hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("\nThe new table\n");
	print_query(hstmt2, "SELECT id, t FROM inh_rep_parent ORDER BY id");
	exec_sql(hstmt2, "DROP TABLE inh_rep_parent");
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	HSTMT		hstmt2 = SQL_NULL_HSTMT;
	SQLINTEGER	id;
	char		t[32];
	SQLLEN		id_ind, t_ind;

	test_connect_ext("UseDeclareFetch=0");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt2);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/* The rows of both tables are at ctids (0,1) to (0,3). */
	exec_sql(hstmt2, "DROP VIEW IF EXISTS inh_ren_child");
	exec_sql(hstmt2, "DROP TABLE IF EXISTS inh_ren_child, inh_ren_child_old,"
			 " inh_ren_parent, inh_ren_other");
	exec_sql(hstmt2, "CREATE TABLE inh_ren_parent"
			 " (id int PRIMARY KEY, t text)");
	exec_sql(hstmt2, "CREATE TABLE inh_ren_child ()"
			 " INHERITS (inh_ren_parent)");
	exec_sql(hstmt2, "INSERT INTO inh_ren_child"
			 " VALUES (1, 'c1'), (2, 'c2'), (3, 'c3')");
	exec_sql(hstmt2, "CREATE TABLE inh_ren_other (id int, t text)");
	exec_sql(hstmt2, "INSERT INTO inh_ren_other"
			 " VALUES (101, 'o1'), (102, 'o2'), (103, 'o3')");

	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
						(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLBindCol(hstmt, 1, SQL_C_SLONG, &id, 0, &id_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLBindCol(hstmt, 2, SQL_C_CHAR, t, sizeof(t), &t_ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "SELECT id, t FROM inh_ren_parent ORDER BY id", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	printf("Updating row 1 through the cursor\n");
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	id_ind = SQL_IGNORE;
	strcpy(t, "c1 updated");
	t_ind = SQL_NTS;
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos UPDATE failed", hstmt);

	/*
	 * The view's ctid and tableoid columns have the values of the keys
	 * of the rows the cursor has not touched yet.
	 */
	printf("Renaming the child and creating a view with its old name\n");
	exec_sql(hstmt2, "ALTER TABLE inh_ren_child RENAME TO inh_ren_child_old");
	exec_sql(hstmt2, "CREATE VIEW inh_ren_child AS"
			 " SELECT id, t, ctid,"
			 " 'inh_ren_child_old'::regclass::oid AS tableoid"
			 " FROM inh_ren_other");

	printf("Updating row 2 through the cursor\n");
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	id_ind = SQL_IGNORE;
	strcpy(t, "c2 updated");
	t_ind = SQL_NTS;
	rc = SQLSetPos(hstmt, 1, SQL_UPDATE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos UPDATE failed", hstmt);

	printf("Deleting row 3 through the cursor\n");
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLSetPos(hstmt, 1, SQL_DELETE, SQL_LOCK_NO_CHANGE);
	CHECK_STMT_RESULT(rc, "SQLSetPos DELETE failed", hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("\nThe table of the cursor\n");
	print_query(hstmt2, "SELECT tableoid::regclass, id, t"
				" FROM inh_ren_parent ORDER BY id");
	printf("\nThe table under the view\n");
	print_query(hstmt2, "SELECT id, t FROM inh_ren_other ORDER BY id");

	exec_sql(hstmt2, "DROP VIEW inh_ren_child");
	exec_sql(hstmt2, "DROP TABLE inh_ren_child_old, inh_ren_parent,"
			 " inh_ren_other");

	replaced_table(hstmt, hstmt2);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt2);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt2);
	test_disconnect();

	return 0;
}

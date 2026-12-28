# Changelog

Release notes for psqlODBC, converted from docs/release.html and docs/release-7.3.html.

## 18.00.0011

Fixes:

- The debug log shows `xxxxx` in place of two more kinds of text in a connection string that can be a password or part of one. The first is an attribute without an `=`, such as the text after the `;` in `PWD=ab;cd` or the whole of `PWD:abcd`. The driver ignores such an attribute, and the log showed it. The second is a `pqopt` value that libpq cannot parse, such as `pqopt={password=ab cd}`. The log showed the word after the blank, and the error message from libpq, which quotes that word, went to the log and to the application. The driver now masks the quoted text in that message as well.
- The debug log does not show how long a password is. A password is logged as `xxxxx`, but the log also gave the length of strings with the password in them: SQLDriverConnect logged the length of the completed connection string, the Unicode conversion routines logged the length of every string they convert, which for SQLConnectW includes the password, and at `Debug=3` two more lines gave such a length. These lengths are not logged. The `szConnStrOut` line gives the size of the application's buffer only. On Windows, the DSN setup does not log the length of an attribute value that it skips as too long.
- The driver does not use an existing file as its log when other users can open that file. Before, it set the mode of such a file to 0600 and wrote to it. Another local user who can read a file of the user that runs the driver, and can write to the directory of that file, could open the file, move it to the path of the log, and then read the log through the open descriptor. The driver now writes its log to the home directory in that case. On Windows the driver checks the DACL of an existing file in the same way and does not change it.
- A transaction command run with SQLPrepare and SQLExecute is followed like one run with SQLExecDirect. Before, a prepared `ROLLBACK TO SAVEPOINT` did not restore the keys of a keyset-driven cursor, so a later positioned update or delete could miss its row. A prepared `SAVEPOINT` could be released by the driver's next statement, a statement after a prepared `COMMIT` was not undone by `SQLEndTran(SQL_ROLLBACK)`, and the statements after a prepared `BEGIN` in autocommit mode were each committed.
- On Windows, a connection made with `Driver=` in place of a data source can enlist in an MSDTC transaction again. Since 18.00.0007 the enlistment failed with `HYC00` and "the connection settings don't fit in the XA open string". The driver refuses a driver name with a brace in it for the string it gives to MSDTC, and a name given with `Driver=` was checked with its surrounding braces still on. Connections through a data source were not affected.
- On big-endian machines, the driver converts text between the encoding of the locale and Unicode. Before, it knew only the little-endian layouts of `wchar_t` and `char16_t`, so the conversion failed on such a machine. SQLGetDiagFieldW, for one, then returned `SQL_SUCCESS` with an empty string and a length of 0. This was seen on s390x, ppc64, sparc64 and hppa.

## 18.00.0010

This release fixes the following vulnerabilities. All releases before 18.00.0010 are affected unless an entry gives a narrower range.

- SQLSetPos updates or deletes the wrong row (CVE-2026-159032, [GHSA-6w5r-hr79-gjj9](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-6w5r-hr79-gjj9), CVSS 3.1 4.8 Medium)
- Connections without TLS or to another host, and passwords in the debug log (CVE-2026-159033, [GHSA-5xx6-75h6-rwr2](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-5xx6-75h6-rwr2), CVSS 3.1 6.8 Medium)
- Applications read or write a large object other than the one intended (CVE-2026-159034, [GHSA-mp53-gcm5-x82x](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-mp53-gcm5-x82x), CVSS 3.1 6.8 Medium)
- Crashes, hangs and buffer overflows with very large or unexpected input (CVE-2026-159035, [GHSA-7f4h-7w7f-mqgr](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-7f4h-7w7f-mqgr), CVSS 3.1 6.4 Medium)
- MSDTC transactions resolved wrongly, and Windows log files other users can read (CVE-2026-159036, [GHSA-x4gr-xprw-vhc7](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-x4gr-xprw-vhc7), CVSS 3.1 7.0 High)
- Buffer overflows with SQL_C_DEFAULT bindings (incomplete fix for CVE-2026-136512) (CVE-2026-159037, [GHSA-7f22-hhmq-j3g2](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-7f22-hhmq-j3g2), CVSS 3.1 7.5 High)
- Memory corruption and lost writes when threads share a connection (CVE-2026-159038, [GHSA-rjwj-v59p-8x69](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-rjwj-v59p-8x69), CVSS 3.1 7.5 High)
- Out-of-bounds access, use after free and double free in keyset and scrollable cursors (CVE-2026-159039, [GHSA-f5r8-8qp3-3jpr](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-f5r8-8qp3-3jpr), CVSS 3.1 8.1 High)

Fixes:

- After an application emptied the IPD of a prepared statement, with SQLFreeStmt(`SQL_RESET_PARAMS`) or by setting `SQL_DESC_COUNT` to a lower value, `SQL_DESC_COUNT` could read back as the old count, and the fields of the dropped records read back as 0. The driver keeps those records for the parameter types the server described. It now reports the count the application set, and SQLGetDescField returns `SQL_NO_DATA` for a record number higher than that count.
- In autocommit mode, an application could disconnect while SQLSetPos or SQLBulkOperations waited for data-at-execution values. After it connected again on the same connection handle, the driver refused every statement. A driver manager may refuse such a disconnect, so this applies to applications that load the driver without one.
- With the NULL date option (`AB=0x8`), a NULL in a `timestamp` column bound as `SQL_C_DEFAULT` cleared only the 6 date bytes of the 16-byte `TIMESTAMP_STRUCT` and reported the length 6. The hour, minute, second and fraction fields kept the values of an earlier row. The driver now clears the whole structure and reports its length.
- In the MSDTC process, `xa_close` for a resource manager could free its connection entry while `xa_commit`, `xa_rollback` or `xa_recover` on another thread was using the entry. That thread then read freed memory. Each call now holds a reference to the entry, and the entry is freed when the last reference is released.
- On Windows, a connection enlisted in an MSDTC transaction could take its TLS mode from `PGSSLMODE` or from a libpq service, with `SSLmode` not set. The connections that MSDTC opens to commit, roll back or recover the transaction did not get that mode. They used `sslmode=disable` and sent the password without TLS. The driver now gives MSDTC the TLS mode of the application's connection. If the driver cannot find that mode, the enlistment fails.
- On Windows, every connection that MSDTC opened through `pgxalib` failed with SQLSTATE `HY090` since 18.00.0008. MSDTC could not recover, commit or roll back a prepared transaction after a failure, so such a transaction stayed prepared on the server, and an enlistment with `XaOpt=3` failed. `pgxalib` passed a negative length for an output string it does not ask for, and the driver has refused that length since 18.00.0008.
- After a `ROLLBACK TO SAVEPOINT` undid a positioned update or delete of an updatable cursor, another thread that then used the connection waited without end. The driver reloads the rows of the cursor after such a rollback, and the reload left the connection locked for the cursor's statement.
- Reading an IRD field with SQLGetDescField or SQLGetDescRec after a failed describe of the statement left the connection locked, so other threads that used the connection waited without end. Inside a transaction, the failed describe also left the transaction aborted. The describe is now rolled back as for SQLColAttribute: to the statement's savepoint with `Protocol=7.4-2`, and with `Protocol=7.4-1` by rolling back the whole transaction.
- With autocommit off, a statement that failed while a data-at-execution parameter array waited for data rolled back rows that the array had already reported as inserted, and the commit reported success. Separately, other threads that used the connection while an execution waited for data waited until the upload ended, and a thread that finished an upload another thread had started waited without end. A call that returns `SQL_NEED_DATA` now ends its statement rollback point. So when a later row of such an array fails itself, only the rows since the last `SQL_NEED_DATA` are rolled back, which matches their status. In a manual-commit transaction, a large object that `SQLPutData` created is left behind when the execution then fails, as it already was in autocommit mode.
- In autocommit mode, SQLCancel after the first SQLPutData of a large-object parameter left open the transaction that the driver had begun for the large object, so the work of later statements was lost at disconnect. When the work was committed, the unfinished large object stayed behind. The driver now removes the unfinished large object when an upload is given up, by SQLCancel or because SQLPutData or SQLParamData fails, and in autocommit mode it commits its transaction. This also applies in manual-commit mode, where the large object is removed and the transaction stays open.
- SQLSetPos and SQLBulkOperations save every row of a rowset in which more than one row sends data at execution. Before, the SQLPutData for the second row failed with `HY010`, autocommit stayed off inside the driver, and the next such save crashed the application.
- SQLBulkOperations with `SQL_UPDATE_BY_BOOKMARK` or `SQL_DELETE_BY_BOOKMARK` and without a bound bookmark column left autocommit off inside the driver while `SQL_ATTR_AUTOCOMMIT` still read on. Later statements were then rolled back at disconnect. The call fails with `HY092` as before, and leaves autocommit as it is.
- With `UseServerSidePrepare=0`, the rows that SQLSetPos and SQLBulkOperations updated or added were committed one by one. `SQLEndTran(SQL_ROLLBACK)` did not undo them, and a multi-row operation that failed kept the rows it had written before the failure.
- With `UseDeclareFetch=1`, a commit that fails while the driver closes a cursor is reported. In autocommit mode the driver commits when it closes the last cursor, and in manual-commit mode it closes cursors before the COMMIT of SQLEndTran. When that commit failed, for example on a deferred constraint, or when the connection turned out to be lost during the close, the statement or SQLEndTran returned success and the work was gone. SQLCloseCursor, SQLFreeStmt with `SQL_CLOSE` and the SQLMoreResults call after the last result can therefore return `SQL_ERROR`; the statement is closed and can be executed again all the same. SQLFreeHandle cannot report such a failure, so close the cursor before freeing the statement.
- In autocommit mode with `UseDeclareFetch=1` and `Protocol=7.4-0`, an error in a later fetch of a cursor, or in a second statement while a cursor was open, left the connection in an aborted transaction after the cursors were closed. Every later query then failed with `25P02`. The driver now rolls back its transaction when the last cursor is closed.
- `SQL_ATTR_QUERY_TIMEOUT` applies to the later FETCH commands of a cursor with `UseDeclareFetch=1`, to the DELETE of SQLSetPos and SQLBulkOperations, to the reload of rows, and to the Parse and Describe that SQLNumResultCols, SQLDescribeCol, SQLDescribeParam and some executions send before the statement runs. Before, these ran under the timeout of whichever statement had run last on the connection, which could be no timeout at all, and in the reverse case a cursor without a timeout could be cancelled by another statement's timeout. Catalog functions that run their query on the application's statement handle, such as SQLProcedures and SQLForeignKeys, run under that handle's timeout too, and statements with different timeouts that alternate send more `SET statement_timeout` commands.
- After SQLSetPos or SQLBulkOperations `SQL_ADD` on an updatable cursor, the driver marks only the added row as added. The driver marked the last row read instead in two cases: with `UseDeclareFetch=1` before the cursor reached its end, or when the INSERT added no row, for example because a `BEFORE INSERT` trigger returned NULL. A row deleted through the cursor there was fetched again, and an update of it through the cursor changed whichever row then held its old `ctid`. An update of the current row after the add could fail with `HY107`. When the INSERT of an add returns `SQL_SUCCESS_WITH_INFO`, the driver also marks the added row as added.
- With `UseDeclareFetch=1`, after an add through an updatable cursor was rolled back, the rows added later through the cursor keep their own keys. An add is rolled back, for example, when the commit that autocommit mode sends after it fails on a deferred constraint. The driver dropped the rolled-back row only from its list of added rows, and left its key and data in its row cache. Each row added later was then shown with the data of the row added before it, and SQLSetPos `SQL_UPDATE` or `SQL_DELETE` on it changed a different added row from the one shown.
- A row that was added and then updated through an updatable cursor stays in the cursor when a later statement of the transaction fails and is rolled back alone (`Protocol=7.4-2`, the default), or when the application rolls back to a savepoint that it set after the update. Before, the driver took the row for rolled back and dropped it from the cursor, although the row was still in the table. The bookmark of the row then named the next row added, so SQLBulkOperations with `SQL_DELETE_BY_BOOKMARK` or `SQL_UPDATE_BY_BOOKMARK` changed that row instead, and rows deleted through the cursor after the add were shown again.
- With `UseDeclareFetch=1`, a rowset that starts on rows added with SQLBulkOperations `SQL_ADD` returns each added row once. Before, when the FETCH sent for that rowset returned no rows because the cursor was already at its end, the first added row was returned twice and the last row of the rowset was left out, so every row after the first had the data of the row before it. SQLSetPos `SQL_UPDATE` and `SQL_DELETE` on such a row then changed the row that follows the one the application was shown.
- With `UseDeclareFetch=1`, `SQL_FETCH_LAST`, a negative `SQL_FETCH_ABSOLUTE`, and `SQL_FETCH_BOOKMARK` with the bookmark of a row added through the cursor return the rows of the rowset asked for, also when the driver has not yet read the end of the result. To find the number of rows, the driver moves the server's cursor behind the last row. A rowset that started in the rows the driver held, or directly behind them, was then completed from the end of the result: the rowset was short or empty, and on an updatable cursor a row added through the cursor filled the place of the missing rows. A bookmark taken from such a rowset named a different row, so a later delete by bookmark could remove a different row from the one shown. The driver reads such a rowset from the server again. When the query of the cursor has a volatile filter, that read can fail with `HY000` and the message "the cursor moved an unexpected number of rows".
- SQLSetPos `SQL_REFRESH` fills the bound buffers, bookmark included, from the row it is asked to refresh. Before, it filled them from the following row, so a later SQLSetPos `SQL_UPDATE` stored that row's values in the refreshed row, and a delete by the bookmark removed the following row.
- SQLRowCount sets the row count to -1 when the statement has none: after a statement such as `SET`, `BEGIN` or `DROP TABLE`, whose command tag carries no count, and after an INSERT, UPDATE or DELETE whose command tag the server sent without one. Before, it returned `SQL_SUCCESS` and left the application's variable as it was.
- SQLColAttribute and SQLGetDescField with `SQL_DESC_LITERAL_PREFIX` or `SQL_DESC_LITERAL_SUFFIX` return an empty string for a column of a numeric type (`int2`, `int4`, `int8`, `oid`, `xid`, `numeric`, `float4`, `float8`, `money`). Before, they returned `SQL_SUCCESS` with length 0 and left the buffer as it was, without a terminating NUL.
- SQLBulkOperations `SQL_ADD`, `SQL_UPDATE_BY_BOOKMARK` and `SQL_DELETE_BY_BOOKMARK` fail with `HY092` "the statement is read-only" on a cursor that is read-only (`SQL_CONCUR_READ_ONLY`), and `SQL_FETCH_BY_BOOKMARK` fails with `HYC00`. After SQLMoreResults moves to a later result of a statement with more than one SELECT, the cursor is read-only. Before, `SQL_ADD` on such a result inserted the row into the table of the first SELECT, and in autocommit mode committed it, also when the call returned an error, and `SQL_FETCH_BY_BOOKMARK` returned a row of that table. `SQL_ADD` on a cursor opened as read-only could crash the application. The default concurrency is `SQL_CONCUR_READ_ONLY`, so an application that adds rows with SQLBulkOperations must set `SQL_ATTR_CONCURRENCY` before it executes the query.
- SQLBulkOperations with a rowset of more than 65536 rows writes each position's own values. Before, for every position *n* from 65536 on, `SQL_ADD` and `SQL_UPDATE_BY_BOOKMARK` stored the values bound at position *n* - 65536 and returned `SQL_SUCCESS`, and `SQL_ADD`, `SQL_UPDATE_BY_BOOKMARK` and `SQL_DELETE_BY_BOOKMARK` wrote the row status of position *n* to element *n* - 65536 of the row status array.
- A keyset-driven cursor, and a static one after a positioned update, reads and writes the rows of a partition or inheritance child in the cursor's own column order. When the child stored its columns in another order, for example a table attached as a partition, the driver returned its values under the wrong column names, and SQLSetPos `SQL_UPDATE` stored them in those columns. A child with extra columns, and a select list that names the table by an alias, failed with "Data Load Error".
- SQLGetDescFieldW no longer frees the same error text twice when two threads read a name field, such as `SQL_DESC_NAME`, of one statement's descriptor into a buffer too small for it. The driver recorded the truncation in the descriptor after it had released the statement's lock, and the application could crash. SQLGetDiagRec and SQLGetDiagField on a statement's ARD, APD, IRD or IPD take the statement's lock too, so they wait while another thread is in a call on that statement, as they already do for the statement handle.
- SQLFreeHandle on an explicit descriptor no longer leaves the freed descriptor in the connection's list when SQLAllocHandle allocates a descriptor on the same connection on another thread at the same time. The driver searched the list without the connection's lock while the allocation could replace it, so the driver could read freed memory, and SQLDisconnect could write into the freed descriptor.
- SQLGetDiagRecW writes the message text when a record after the first does not fit the buffer. The driver divides a long message into records of the size the first request set, so a later record read into a smaller buffer is truncated. The function returned `SQL_SUCCESS_WITH_INFO` and the record's length for it but left the buffer as it was, without a terminator. It returns the text cut to the buffer and terminated, as SQLGetDiagRec does. A record exactly as long as the buffer is reported with its own length, not one less. For an environment handle, a message at least as long as the buffer is returned cut to the buffer with `SQL_SUCCESS_WITH_INFO`; the function returned `SQL_SUCCESS` for it, and left the buffer as it was when the message was longer than the buffer.
- SQLGetDiagRec on a statement or a descriptor that has a message returns `SQL_ERROR` for a record number of 0 or below, as ODBC requires. So does SQLGetDiagField for `SQL_DIAG_MESSAGE_TEXT`, `SQL_DIAG_NATIVE` and `SQL_DIAG_SQLSTATE` on such a statement, and for `SQL_DIAG_SQLSTATE` on such a descriptor. The driver returned the next piece of the message for such a number. unixODBC reads every record of a message in the application's first diagnostic call and counts them in a 16-bit number, which goes from 32767 to -32768. For a message of more than 65535 records, such as a notice of more than 33.5 MB read in records of 511 bytes, the driver then went on from record 0 to record 1 again, and the application's first SQLGetDiagRec call did not return.
- When the driver parses a statement itself, such as for an updatable cursor or with `Parse=1`, it gives up the parse of a select list whose `*` would expand to more than 32767 columns, before it allocates them, and leaves the statement to the server. Each `*` stands for the columns of every table in the FROM list, so a short statement could make the driver allocate memory for millions of columns: a statement of 4.7 kB with 1000 `*` over 300 references to `pg_class` took the application's process to about 1.3 GB before the statement was sent. With `Parse=1`, SQLNumResultCols on such a prepared statement returned a column count cut to 16 bits, such as -25536 for 40000 columns; it returns the server's error instead.
- With `Debug=1`, the debug log of a statement that the driver parses itself, as with `Parse=1`, grows in proportion to the length of the statement. The parser logged the rest of the statement for every token, and a line for every field it moved past an expanded `*`, so the log grew with the square of the statement length. Preparing a statement with 1000 `*` over a one-column table and asking for its number of result columns wrote 40 MB of log.
- SQLProcedureColumns and SQLTablePrivileges cut a procedure, schema, table, grantor or grantee name that the server sends to 127 bytes, as SQLTables and SQLColumns do. The driver copied each name into every row of the result, once per parameter or per privilege, so long names and many rows made the application's memory grow with their product: a reply of 155 kB for a procedure with 8000 parameters took the process to about 1 GB. Names from a stock server have at most 63 bytes and are unchanged.
- In a locale whose decimal separator is not `.`, such as German or French, a character or binary value bound to a `SQL_REAL`, `SQL_FLOAT` or `SQL_DOUBLE` parameter, or to a character parameter the driver knows to be `float4`, `float8` or `numeric`, is sent without changing the application's buffer. Before, the driver replaced the separator with `.` in the buffer itself: the application's data changed, and an application whose buffer was not writable, such as a string constant or a file mapped read-only, crashed. SQLSetPos and SQLBulkOperations changed bound column buffers in the same way. A second parameter bound to the same buffer as a character type is sent as the application wrote it.
- Executing the bare statement `insert` with a parameter array whose rows are all `SQL_PARAM_IGNORE` no longer reads past the end of the driver's copy of the statement text. When the driver sends no statement, it looks in the text for the table name for `SELECT @@IDENTITY`, and it stepped over the character after `insert` without testing it. Only white space may separate `insert` and `into`: a text such as `insert,into t` is no longer taken as naming `t`, and a text such as `insertinto t` is.
- The query timeout of a statement (`SQL_ATTR_QUERY_TIMEOUT`) applies to the queries that SQLColumns, SQLStatistics, SQLSpecialColumns, SQLPrimaryKeys and SQLTables run, to the lookup of a table's columns that the driver makes to describe a result or to open a keyset-driven cursor, and to the key lookup of SQLColAttribute with field 1212 (`SQL_CA_SS_COLUMN_KEY`). Before, the driver ran these queries without a timeout, and after a statement that had one, it set the session's `statement_timeout` to 0 for them. A call that had to wait for a lock on the table, for example while another session held an ACCESS EXCLUSIVE lock on it, waited until the lock was released. A catalog function that the timeout ends fails with `HY000`. The SELECT of a keyset-driven cursor fails with `57014`, and can take up to twice the timeout to fail, because its column lookup and the query each wait for the timeout. SQLProcedures, SQLProcedureColumns, SQLTablePrivileges, SQLColumnPrivileges and, on PostgreSQL 8.1 and later, SQLForeignKeys run their queries with the `statement_timeout` that the session last had.
- SQLDescribeCol reads the column list of a result's table from the server again at most once, also when the result has `bit(n)` columns, or `varbit(n)` columns with n from 1 to 3. The driver does not find such a column in its copy of the table's column list, and it read the whole list again for each of them: describing `SELECT *` on a table with 300 `bit(8)` columns took 301 catalog queries.
- The completed connection string that SQLDriverConnect returns puts the value of `DATABASE`, `SERVER`, `PORT`, `UID` or `ExtraSysTablePrefixes` in braces, with each `}` doubled, when the value contains a `;` or starts with `{`. Before, such a value was written as it is, and when the application connected again with that string, the text after the `;` was read as further keywords. The user name can come from libpq, so a role named `u;SERVER=host2;UID=` that logged in through `pqopt={user=...}` sent the password of the next connection to `host2`. This also affects an `ExtraSysTablePrefixes` value with more than one prefix, which the documentation separates with `;`. When the driver reads a connection string, the braces around a value of `Database`, `Servername`, `Port`, `UID` or `ExtraSysTablePrefixes` are not part of the value, as docs/config.html describes. Before, `UID={x}` logged in as the user `{x}`. A value that starts with `{` must itself be written in braces: the user `{x}` is `UID={{x}}}`. The Windows DSN setup dialog writes its connection string in the same way. On Windows, `SQLConfigDataSource` reads the attributes it is given for these five keywords in the same way, so the attribute `UID={u}` stores the user `u` in the DSN, where it stored `{u}` before.
- A batched INSERT executed with a parameter array is not folded into one multi-row INSERT when the statement text has more than one statement, or when its VALUES tuple is under a WITH clause or is an operand of UNION, INTERSECT or EXCEPT. The driver folded such a statement, so the server ran the rest of the text once per chunk of rows instead of once per row. For `INSERT INTO t SELECT ... FROM t UNION ALL VALUES (?, ?)`, or for `INSERT INTO log SELECT ...; INSERT INTO t VALUES (?, ?)`, the query in front of the tuple ran fewer times and inserted fewer rows. These statements go to the server one row at a time, as with `BatchSize=1`. So does an INSERT into a table named `union`, `intersect`, `except` or `with` after a schema without quotes, as in `INSERT INTO s.union VALUES (?)`. With `LFConversion=1`, the default on Windows, a CR LF pair between VALUES and its tuple no longer prevents the fold.
- On Windows, the commit of an MSDTC transaction returns "aborted" when one of its enlisted connections lost work of the global transaction, because its transaction was rolled back or its session was lost. The driver voted yes for that connection, so MSDTC committed the other participants and the commit returned success. This happened when the connection's transaction had failed, for example after SQLGetData could not open a large object, and the server answered `PREPARE TRANSACTION` with `ROLLBACK`; when the driver had found the connection's session lost before the commit; and with `Protocol=7.4-1`, when the driver had rolled the transaction back after a statement error, and the statements after the error were committed without the ones before it. With `Protocol=7.4-0`, a statement error in an enlisted connection aborts the global transaction, also when the application goes on after the error. With `Protocol=7.4-1`, so does an error in any statement except the one that began the connection's transaction: the rollback after that error discards only the failed statement, and the statements after it stay part of the global transaction.
- On Windows, an MSDTC prepare, a one-phase commit, or an abort that comes before the prepare waits for the statement that is running on the enlisted connection to finish. A `COMMIT PREPARED` or `ROLLBACK PREPARED` after the prepare does not wait. The commit ran on a copy of the connection that had no transaction, so it reported success and the statement's work was lost. An abort during the first statement of the transaction sent no `ROLLBACK`, and the application's next commit, such as SQLEndTran, committed that statement's work. Each of these now takes as long as the running statement.
- On Windows, pgxalib returns `XAER_RMFAIL` from `xa_commit` and `xa_rollback` when `COMMIT PREPARED` or `ROLLBACK PREPARED` fails or cannot be sent, for example because the connection was lost. It returned `XAER_RMERR`, which tells MSDTC that a branch it asked to commit was rolled back, or lets it forget a branch it asked to roll back, while the server still held the branch prepared with its locks. With `XAER_RMFAIL`, MSDTC retries the branch. An error on a working connection, such as a missing permission, also gives `XAER_RMFAIL`, so MSDTC retries there too. A `42704` error, for a branch the server does not know, still gives `XA_HEURHAZ`.
- A column bound as `SQL_C_DEFAULT` fails with `07006` when its C type is fixed-length and longer than the buffer. Before, the driver wrote the value past the end of the buffer. The buffer is as long as the C type the column was described with. The description used is the one for the result that was open, or the prepared statement that was about to run, when the column was bound. A column is bound with SQLBindCol, or with `SQL_DESC_DATA_PTR` in the ARD the driver allocates with the statement. If the column was not described by then, the description used is the first one after that. When `BufferLength` is not 0 and is shorter than that C type, the buffer is only as long as `BufferLength`. Without such a description, the buffer is as long as the `BufferLength`. In a column-wise row array, the distance between two rows is the length of the C type. ODBC permits a `BufferLength` of the whole array for a fixed-length C type. Such a `BufferLength` does not make the buffer longer. 18.00.0007 has a check for a column whose type changed after it was described. That check compares the column's type only with the last description of the statement's current result. So before, an application could do one of four things without binding the column again. It could run its query again with SQLExecDirect, or describe the column again. It could move to the next result with SQLMoreResults, or fetch rows by bookmark with SQLBulkOperations. If the column had become wider, the driver then wrote data past the application's buffer. For example, it wrote 12 bytes of a `uuid`, chosen by the table's owner, past a 4-byte integer. It wrote more for each row of a column-wise row array. A parameter value that widens a result column in a batch did the same. A fetch by bookmark fails with `07006` when the number of columns differs from the cursor's result. It also fails with `07006` when a column bound as `SQL_C_DEFAULT` has a different default C type from the one in the cursor's result. This is also true if the column was never described. A fetch by bookmark that fails reports its error on the application's statement. A column read with SQLGetData as `SQL_C_DEFAULT` fails with `07006` in two cases. In the first, its C type is fixed-length and longer than a `BufferLength` other than 0. In the second, its default C type differs from the type the column was last described with for the current result. When a single statement runs with a parameter array, a description of one of its results applies to every result of the array. SQLExecute keeps a description of the first result. SQLExecDirect and SQLPrepare also keep it when they are called again with the same text. They keep it even after SQLMoreResults has returned `SQL_NO_DATA`. They do not keep a description of a later result. Before, an application could size a buffer from the description of an earlier execution or an earlier result of the array. The table's owner could then widen the column, or a parameter value could widen a result column in a parameter array. SQLGetData with a `BufferLength` of 0 then wrote the wider C type past that buffer. SQLDescribeCol describes a column for this check only when the application asks it for the column's type. SQLColAttribute describes a column for this check, except with the fields that do not tell the application the column's type. Those fields are `SQL_DESC_LABEL`, `SQL_DESC_NAME`, `SQL_DESC_NULLABLE`, `SQL_DESC_SCHEMA_NAME`, `SQL_DESC_CATALOG_NAME`, `SQL_DESC_TABLE_NAME`, `SQL_DESC_UPDATABLE`, `SQL_DESC_BASE_COLUMN_NAME`, `SQL_DESC_BASE_TABLE_NAME` and `SQL_DESC_UNNAMED`. An application that reads a result of a parameter array as `SQL_C_DEFAULT` gets `07006` when the column has a different type from the one in the result the application described. An application that passes a `BufferLength` smaller than the C type of the column gets `07006`.
- A procedure call with an output parameter, such as `{? = call f()}`, does not store its result row into bindings left from an earlier query. Those are the column bindings and the bookmark binding left on the statement handle. `SQLFreeStmt(SQL_CLOSE)` keeps those bindings. Before, the call wrote into them when it executed, before the application asked for a fetch. A column bound as `SQL_C_DEFAULT` took the C type of the call's result. So a call to a function that returns a `uuid` wrote 16 bytes into a 4-byte buffer. The function's owner chose the 12 bytes past the buffer. The row of the call is still fetched into the bindings when the application calls SQLFetch.
- SQLDescribeCol and SQLColAttribute can report a string constant of the select list, such as `'Y'` in `SELECT *, 'Y' FROM t`. Once the server has described or executed the statement, the server returns a column at the constant's position. When that column has a different default C type from the constant, the two functions report the constant with the type of that column. With `Parse=1`, a table column can have a cached type that differs from the type in the server's description of a prepared statement. Such a column is reported with the server's type, as it is after execution. A fetch of a column bound as `SQL_C_DEFAULT` is checked against the type the column was described with. This is also true when the type was reported from the driver's own parse of the statement. Before, the following happened on an updatable static or keyset-driven cursor, or with `Parse=1`. After the table's owner had added a column in another session, the driver reported the constant as a `VARCHAR` of its length. The reason is that the driver expands `*` from column information it keeps per connection. The fetch then stored the added column, for example a 16-byte `uuid`, into the buffer sized for the constant. The owner chose the bytes past the buffer. A constant that the server gives another type, as in a `UNION`, did the same. With `Parse=1`, a table column described between SQLPrepare and SQLExecute was not checked at all. One that another session had altered was written past its buffer. A column described before execution with a type that later proves wrong now fails the fetch with `07006`.
- The owner of a table can change the types of two or more of its columns in another session. SQLColAttribute then reports each changed column with the octet length, column size and display size of its new type. Before, this was wrong on an updatable static or keyset-driven cursor, or with `Parse=1`, on a connection that had read the table before the change. After the first changed column that it described, the driver gave every other changed column the new SQL type with the old type's lengths. An application could size an `SQL_C_DEFAULT` buffer from that octet length. The fetched value was then written past the buffer. For an `int4` column changed to `uuid`, that was 12 bytes chosen by the owner. It was as many again for each row of a row array. This has happened since 18.00.0007.
- A `bit(1)` result column is reported as `SQL_BIT`, as SQLColumns reports it. With `SQL_C_DEFAULT` it is fetched as `SQL_C_BIT`. A longer `bit(n)` column is reported as `SQL_VARCHAR` with column size n. Before, the driver took 4 from the typmod of a `bit` result column, although that typmod does not have a header. So `bit(5)` was reported as `SQL_BIT`, while `SQL_C_DEFAULT` stored it as a string. An application could bind such a column by its description: an array of one-byte values with a `BufferLength` of the whole array. ODBC permits that, because `SQL_C_BIT` ignores `BufferLength`. The driver then moved forward by that `BufferLength` for each row and wrote the row's string past the end of the array. The owner of a table could cause this by changing a column to `bit(5)`. Before, `bit(1)` was reported as `SQL_VARCHAR`. `bit(1)` to `bit(4)` had column size 255, and `bit(n)` for larger n had column size n-4. With `Parse=1`, a column described before execution takes its typmod from the driver's column information. So `bit(1)` and `numeric(p,s)` with `NumericAs` are described the same as after execution.
- SQLSetPos with `SQL_UPDATE` and SQLBulkOperations with `SQL_ADD` read a column bound as `SQL_C_DEFAULT` with the C type the fetch stores into it. They send the value as the type of the column in the result. Before, they read the buffer as the default C type of the parameter's SQL type. The driver took that SQL type from column information it keeps per connection. When the two C types differed, they read past the buffer and sent the bytes after it to the server. That was 4 bytes for a `money` column, which is fetched as an `SQLREAL` but was read as an `SQLDOUBLE`. It was also 4 bytes after a column that the table's owner had changed from `bigint` to `real` in another session. That column was read as an `SQLBIGINT`. The owner could read those bytes back from the table. In a column-wise row array the driver also stepped through the buffer at the wrong width. The value of a column whose type another session has changed is sent as its new type, so it is stored as fetched. A `money` column bound as `SQL_C_DEFAULT` is read as the `SQLREAL` the fetch stores. An application may have bound an `SQLDOUBLE` for it, because it is described as `SQL_FLOAT`. For that application, the fetch writes only the first 4 bytes of that buffer, and the update reads only those. The fetch did the same before. A column bound as `SQL_C_DEFAULT` with a `BufferLength` shorter than the C type of the column in the result fails with `07006`, as the fetch does. Before, it was read past the buffer: a 4-byte buffer bound with `BufferLength` 4 for a `bigint` column was read as 8 bytes.
- This concerns the NULL date option (`AB=0x8` in the extra options). With that option, a NULL `date`, `timestamp` or `timestamptz` value can be fetched into a column-wise bound array of `SQL_C_DATE`, `SQL_C_TYPE_DATE` or `SQL_C_DEFAULT`. The value goes into its own element of the array. Before, the driver placed the empty date of row n at n times `BufferLength`. For a fixed-length C type, ODBC lets an application set `BufferLength` to more than the size of one element, such as the size of the whole array. A NULL in row 2 or later of a rowset then wrote zeros past the array, or over another row. The row's own element kept the previous rowset's date. Any user who can store a NULL date in a table the application reads could cause this. An empty date is also stored when the application passed a `BufferLength` of 0, as for a date that is not NULL. Before, the driver reported truncation and left the buffer unchanged.
- SQLSpecialColumns with `SQL_BEST_ROWID`, for a table without oids, returns its result columns with the types ODBC defines, as for `SQL_ROWVER`: `DECIMAL_DIGITS` and `PSEUDO_COLUMN` are Smallint. Before, the driver returned the reply of its catalog query, in which these two columns were 4-byte integers. So an application that bound them as `SQL_C_DEFAULT` to `SQLSMALLINT` variables had 2 bytes written past each variable. That happened for any table with a primary or unique key. A hostile server could choose those types and write more. The values of the key columns change to match SQLColumns. `DATA_TYPE` is the SQL type code instead of the type name. `COLUMN_SIZE`, `BUFFER_LENGTH` and `DECIMAL_DIGITS` are those SQLColumns reports for the column. `PSEUDO_COLUMN` stays `SQL_PC_NOT_PSEUDO` and `SCOPE` stays NULL.
- With `UseDeclareFetch=1`, a backward scroll fails with "the cursor moved an unexpected number of rows" when the server reports that its cursor moved more rows than the driver asked for. Before this change, the driver accepted such a count. A large enough count made the driver take the rows of the rowset from memory before the start of its row cache. A hostile server could use this, and so could someone on the network who poses as the server on a connection without `sslmode=verify-full`. Either could make SQLFetchScroll return wrong rows, or return other memory of the process as column data, or crash the application. In a locale with a decimal comma, either could also make the driver write a byte into that memory.
- With `UseDeclareFetch=1`, the driver sends a MOVE to find the end of the result for SQLFetchScroll with `SQL_FETCH_LAST`, a negative `SQL_FETCH_ABSOLUTE` row or a negative `SQL_FETCH_BOOKMARK` offset. Such a fetch fails when that MOVE fails, or when the reply to it ends the transaction. The first case fails with `HY000` "move error occurred". The second case fails with `07005` "The cursor was closed by the end of the transaction.". Before this change, the driver continued as if the move had succeeded. When the cursor's query failed at a later row, the last row read so far came back as the last row of the result. The transaction was left aborted. A hostile server could make the driver size its row cache from a forged row count. So could someone on the network who poses as the server on a connection without `sslmode=verify-full`. The driver then wrote past the cache or freed it twice.
- A keyset-driven cursor returns the right rows when the application goes back to the first rowset with `SQL_FETCH_NEXT` from before the first row, as after `SQLFetchScroll(SQL_FETCH_ABSOLUTE, 0)`. Before this change, the driver kept the rows it had cached for a later rowset, and the first rowset came back with all columns NULL. When an update or delete through the cursor had been rolled back, the driver read the row again. It also wrote that row into memory before the start of its row cache, and freed a value it read from there. This could crash the application. This problem occurs only with a table whose rows the driver caches in part: a table with an `int4` serial or identity key, with OIDs, or with an inheritance child.
- With `UseDeclareFetch=1`, a rollback of the whole transaction closes an updatable cursor. When rows were added through that cursor with SQLSetPos or SQLBulkOperations (`SQL_ADD`), the cursor then fails with `07005` "The cursor was closed by the end of the transaction.". Before this change, the driver could wrongly treat such a cursor as one whose rows were all cached, and keep using it. A later `SQL_ADD` then wrote past the end of the driver's keyset. `SQL_DELETE` or `SQL_UPDATE` changed a different row from the one the application showed. A value that makes a statement fail, such as a duplicate key, can cause the rollback with `Protocol=7.4-1`. With the default protocol, only a `ROLLBACK` sent as SQL text causes it. At a commit, the driver also keeps such a cursor open when it has read all its rows. Before this change, when `ROLLBACK TO SAVEPOINT` had taken the added rows back, the commit closed the cursor. A later `SQL_DELETE` or `SQL_UPDATE` then changed a different row from the one the application showed.
- A keyset-driven cursor can be scrolled when its result has only the key columns that the driver adds. This happens when another session drops all columns of a table with an inheritance child while the connection has the table's columns cached. It also happens when a hostile server sends such a reply. Before this change, a fetch that needed more rows than the previous fetch freed the driver's row cache twice. That aborted the application.
- SQLSetPos works on the rowset of the last fetch when the application has changed the rowset size since then (`SQL_ATTR_ROW_ARRAY_SIZE` or `SQL_ROWSET_SIZE`). With row number 0, `SQL_REFRESH`, `SQL_UPDATE` and `SQL_DELETE` act on the rows the fetch returned. `SQL_ADD` adds as many rows as the rowset size of that fetch. A row number past the end of that rowset fails with `HY107`. Row number 0 fails with `HY107` when the last fetch did not return a row, except for `SQL_ADD`. Before this change, SQLSetPos used the new size. After the size was enlarged, `SQL_REFRESH` wrote past the application's bound arrays. `SQL_UPDATE` and `SQL_DELETE` changed rows outside the rowset. `SQL_ADD` and `SQL_UPDATE` stored the bytes that followed the rowset in the bound arrays.
- SQLBulkOperations `SQL_ADD`, `SQL_UPDATE_BY_BOOKMARK` and `SQL_DELETE_BY_BOOKMARK` fail with `HY092` "the statement is read-only" when the cursor is read-only. SQLSetPos refuses such writes as well, with its own SQLSTATE. The driver makes a cursor read-only for a query it cannot update, such as one that starts with `WITH` or `EXPLAIN`. It reports that with `01S02` at execution. Before this change, the bulk operation on such a cursor could crash the application. In other cases it sent the INSERT or UPDATE and then failed.
- A keyset-driven cursor keeps all its rows when the driver fails to read some of them again. This happens, for example, when a row makes an expression in the select list fail with "division by zero", or when a column of the query was dropped. The fetch fails with the server's error, as before. Before this change, the cursor was left with only the rows of the failed reply. Its row count dropped. Positioned operations acted on rows other than the ones the application had been shown. After a delete through the cursor, a fetch of a row past those rows read past the driver's keyset and crashed the application. A database user who can insert a row into the table can cause the failure.
- This fix applies when an application uses one connection from several threads, each with its own statement, and has a transaction open. A call on one statement does not act on the statement that another thread is executing. Before this change, a call that did not send a query to the server used that statement's rollback state as its own. SQLGetData on a row that was already fetched is such a call. When the call failed with `Protocol=7.4-1`, it rolled back the other thread's transaction. Yet that thread's calls and its commit returned success. With the default `Protocol=7.4-2`, the failed call could send its rollback on the connection while the other thread was using it. That corrupted memory in the application. When the call succeeded and the other thread's statement failed, that statement was not rolled back to its savepoint. The transaction was left aborted. Some calls run queries of the driver's own, for example a catalog function like SQLColumns. Such a call now holds the connection's lock until its rollback is done. So a call from another thread does not take the connection in between. The problem needed a driver manager that does not serialize the calls on a connection, such as unixODBC without `Threading=2`.
- After the connection to the server is lost, a call on a statement replaces that statement's diagnostics. It now does so under the statement's lock. Before this change, SQLCancel did so without the lock. Every other statement function also did so before it took the lock. Another thread could be in a call on the same statement and replace the diagnostics too. Both threads then freed the same message, which crashed the application or corrupted its memory. A server or a network peer that closes the connection could cause this in an application that calls SQLCancel from another thread. On a lost connection, SQLCancel on a statement that another thread is using now returns the result of the cancel. It does not change the diagnostics of that thread's call. Before this change, it always returned `SQL_ERROR` and replaced them.
- This fix applies with `Parse=1` when threads share a connection. The driver does not replace its cached column list for a table while statements on other threads read it. Before this change, the problem started when a table got columns after the driver had cached its list. Describing a result column of that table made the driver read the list again and store it in place. A statement that was expanding `*` over the table on another thread could then write past the memory it had allocated for its columns. It could also crash. The owner of such a table could cause this by adding columns to it. A statement parsed before the new list was read keeps the columns it found until it is prepared again or freed.
- The server reports the `standard_conforming_strings` and `server_encoding` settings to the driver. When threads share a connection, the driver now reads them under the connection's lock. The driver scans a statement for parameter markers or literals, for example in SQLNumParams or SQLPrepare. Before this change, that scan read the settings while another thread's query could receive a new value of a setting. A new value freed the memory being read. The application could crash. A server could cause this. So could a view or function that changes a reported setting such as `application_name`. Now a scan of statement text on one thread waits while another thread's query is running on the same connection.
- This fix applies when threads share a connection, each with its own statement. Two things do not run at the same time: closing or replacing a statement's results, and the end of a transaction. A commit or rollback closes the cursors of every statement of the connection. Before this change, the thread that owns a statement could be closing the same cursor at that moment, for example in SQLFreeStmt or SQLCloseCursor. Both threads then closed the cursor and freed its name. That could fail the commit and crash the application. This happened with `UseDeclareFetch=1`, and with a commit that the driver sends itself in autocommit mode. With the default settings and autocommit off, memory could be corrupted in the same way. That happened when statements closed their keyset-driven cursors while another statement failed. With `UseDeclareFetch=1` in autocommit mode, SQLSetPos or SQLBulkOperations on a cursor at the end of its result could also deadlock with a query running on another thread. Now SQLFreeStmt, SQLCloseCursor and a new execution of a statement wait while another thread's query is running on the same connection. An SQLEndTran on the environment handle now ends the transaction of each connection under that connection's lock. SQLEndTran on a connection handle already does that.
- When threads share a connection, a call on another thread can free the connection's error message. A statement's diagnostics do not copy the message while that happens. Before this change, SQLGetDiagRec and SQLGetDiagField on a statement could return text from other data that reused that memory, such as the SQL of another thread's statement. They could also crash. A failed execution copied the message in the same way. So did the debug log (`Debug=1`) when a statement error was logged, and a crash was also seen there.
- This fix applies when threads share a connection with autocommit off. For some statements the driver describes the parameters first, for example a `SQL_VARCHAR` parameter of size 5 with the default `BoolsAsChar=1`. SQLExecute of such a statement now keeps the connection until the call ends. Before this change, the driver released the connection after the describe while the call's savepoint stayed in use. A statement on another thread could then run between two rows of a parameter array. When that statement failed, its rollback removed the rows inserted so far. Yet SQLExecute reported every row as inserted, and the commit succeeded. The two threads could also use the connection at the same time, which hung the application or corrupted its memory. Another user whose input makes any statement on the connection fail could cause the loss. While such a call waits for data at execution (`SQL_NEED_DATA`), other threads can use the connection, the same as before this change.
- The driver keeps a table name for `SELECT @@IDENTITY`, and an INSERT replaces it. When threads share a connection, an INSERT on one thread does not replace that name while another thread replaces or reads it. Before this change, two threads that inserted at the same time could free the same memory twice and crash the application. A statement with `@@IDENTITY` prepared on another thread could read freed memory.
- On Windows, the driver gives MSDTC an XA library (pgxalib). That library now searches its table of resource managers only under the lock that protects the table. Before this change, six of its XA calls searched the table without the lock. At the same time, `xa_open` or `xa_close` for another resource manager could change the table on another thread. The six calls could then read freed memory, fail with `XAER_RMERR`, or crash the MSDTC process. `xa_start` for a resource manager that was not opened now returns `XAER_RMERR`.
- A connection without `SSLmode` leaves the TLS mode to libpq in three cases. The first is when `pqopt` names a libpq service. The others are when `PGSERVICE` or `PGSSLMODE` is set to a value that is not empty. Before this change, the driver passed its default `sslmode=disable` to libpq for every connection without `SSLmode`. libpq uses a parameter it is given in place of the `sslmode` of a service and in place of `PGSSLMODE`. So a service with `sslmode=verify-full`, named as `pqopt={service=name}`, connected without TLS and without an error. Someone on the network could then pose as the server and ask for the password in clear text. This is a behaviour change. A connection to a service without `sslmode` gets libpq's default `prefer`; before, it got `disable`. `PGSSLMODE` takes effect when `SSLmode` is not set. So a connection to a server without TLS fails when `PGSSLMODE` asks for TLS. An `SSLmode` in the DSN or the connection string, including `SSLmode=disable`, takes precedence over the service and the environment, the same as before. A connection can lack `SSLmode` and have a `pqopt={sslmode=...}` with a mode other than `disable`. That connection is refused as a conflicting option, the same as before, when the driver passes its default. The driver passes its default when `pqopt` does not name a service and `PGSERVICE` and `PGSSLMODE` are unset or empty. Otherwise libpq gets the `sslmode` of `pqopt`. libpq uses that mode in place of the mode of the service and of the environment; before, that connection was refused. The Windows setup and connection dialogs show a mode that is not set as `disable`. They leave it not set when that entry is still selected on OK. An empty `SSLmode=` means that the mode is not set; before, it meant `disable`. The completed connection string of a connection without `SSLmode` gives `SSLmode=` with an empty value, or leaves the keyword out. So a connection made again with that string follows the same rule.
- A data source name written in braces, as in `DSN={Sales DB}`, selects the settings of that data source. Before this change, the driver looked the data source up under the name with its braces and did not find one. It then connected without any of the settings of the data source and without an error. A data source with `SSLmode=verify-full` then connected without TLS when the connection string gave the host, the user and the database. Someone on the network could pose as the server and ask for the password in clear text. The driver manager had found the data source and loaded the driver from it. The completed connection string gives the name without braces. It gives the name in braces only when the name contains a `;` or starts with `{`.
- `%00` in a percent-encoded connection-string value stays in the value as the three characters `%00`. Before this change, the driver decoded it to a NUL byte and kept only the part of the value before it, without an error. An application may put an end user's text into `pqopt` before its own libpq options, such as `channel_binding=require`, and percent-encode the value. In such an application, the end user could remove those options. The same applied to `PWD`, `ConnSettings` and `SSLmode` in the connection string. It also applied to the password and `ConnSettings` of a DSN. A value cannot contain a NUL byte. So a password with `%00` in it is sent with `%00`; before, it was cut there. A value in braces is not decoded and is not affected.
- A data source name, `Servername`, `Port`, `Database` or user name longer than 255 bytes makes the connection fail with `08001` "The value of ... is too long". The message names the setting as `DSN`, `Servername`, `Port`, `Database` or `Username`. Before this change, the driver cut such a value to 255 bytes, or `Port` to 9 bytes. It then connected with the part it kept, without an error. An application may build the server name from text an end user gives and a suffix of its own, such as `<tenant>.db.internal`. When the text was long enough, the driver cut the suffix off. The connection, with the application's password, then went to a host the end user chose. This applies to values in the connection string and in the DSN. It also applies to the data source and user name passed to SQLConnect. A value of the DSN that is too long does not fail the connection when the connection string gives the same setting. `Port` accepts up to 255 bytes. So a list of ports for several hosts, such as `5432,15432`, works; before, it was cut to `5432,1543`.
- The driver ignores blanks before and after a keyword of the connection string, as in `DSN=prod; SSLmode=verify-full` or `SSLmode =verify-full`. Before this change, it read the blanks as a part of the keyword and did not find a keyword of that name. It dropped the setting without an error. So `SSLmode=verify-full` written this way connected without TLS. Someone on the network could pose as the server and ask for the password in clear text. This is a behaviour change: every setting written with blanks around its keyword, such as ` DSN`, ` PWD` or ` pqopt`, takes effect. Before, it was ignored. unixODBC already finds the data source named in `UID=app; DSN=prod`. So the driver reads the settings of the same data source that the driver manager used when it loaded the driver. Blanks in a value are a part of the value, the same as before. A misspelled keyword is ignored without an error, the same as before.
- With debug logging on, when the driver cannot be sure where a value in braces ends, it masks the logged connection string from that value to the end. That is a value without a closing brace, a value with text after its closing brace, or a value with a `}` after a byte above 0x7F. Before this change, the mask ended a value in braces at the first `}` byte. It did so even when that byte was the second byte of a character in GBK, BIG5 or SJIS. It copied the rest of the attribute unchanged. A password could start with a character like that, for example `倉` in GBK, and be escaped one character at a time, so that this byte was not doubled. Such a password appeared in the log from that byte on. When a value before `PWD` did not have its closing brace, the masking code read the password as part of that value and logged the password. The driver refuses both connection strings with `Connection string parse error` when it reads them, but it has logged them by then. It refuses the first one because it refuses every value in braces with a `}` after a multibyte lead byte. The same applied to the completed connection string. The driver logs that string after it has connected, and it puts `pqopt` and `ConnSettings` in braces in that string. A line of the log can show less than before, for example after `Database={café}`. These passwords have been logged since 18.00.0007.
- With debug logging on, a password or other secret in `pqopt` is masked in the log in two more cases. The first is when `pqopt` is written without braces and percent-encoded, as in `pqopt=application_name=app+password=...`. The second is when `pqopt` holds a `postgresql://` or `postgres://` URI. Before this change, the mask read the value as `keyword=value` pairs the way it was written. But the driver decodes `+` and `%XX` before libpq reads the value, and libpq also accepts a URI. So these secrets were logged in clear text. The connection string in the log shows such a value of `pqopt` as `xxxxx`. For a URI, it shows the prefix as written, followed by `xxxxx`, as in `postgresql://xxxxx`. A URI that is not in braces and has `+` or `%` in it is shown as `xxxxx`. The `key='pqopt'` line shows the value as libpq gets it: decoded, without its braces, and with its secrets masked. libpq refuses a keyword with a character other than a letter, a digit or `_`, such as `{password`. The `key='pqopt'` line masks everything from such a keyword on. The 18.00.0008 fix for secrets in the debug log (CVE-2026-138405) did not cover these forms. The form with `+` was masked in 18.00.0003 to 18.00.0006.
- A large-object column whose value is OID 0 is returned as NULL only to an application that gave an indicator for it. Without an indicator, SQLFetch and SQLGetData fail with `22002`, as they do for any other NULL. Before, the fetch reported success and left the application's buffer unchanged. SQLForeignKeys made such a fetch into an uninitialised buffer of its own when the server reported a version before 8.1. It then put the contents of that buffer into the next query it sent. So a hostile server could read bytes of the application's stack. So could someone on the network who poses as the server on a connection without `sslmode=verify-full`. The length and the indicator of a column can be bound to different places with `SQL_DESC_OCTET_LENGTH_PTR` and `SQL_DESC_INDICATOR_PTR`. In that case the `SQL_NULL_DATA` for OID 0 goes to the indicator. This has happened since 08.04.0200.

- A large-object parameter can be sent at execution time as hexadecimal text (`SQL_C_CHAR` bound as `SQL_LONGVARBINARY` for an `lo` column). Such a parameter stores NULL when the application sends `SQL_NULL_DATA` with SQLPutData. Before, the driver read the indicator as a length of 0. This caused harm when an earlier execution on the statement handle, or an earlier row of the same parameter array, had stored a large object for that parameter. The row then got that same large object, and every call reported success. A user of an application that shares one statement handle between users could then read the previous user's document. On the first execution the statement failed with "unexpected NULL parameter value". A null or default indicator sent with SQLPutData after data for a large-object parameter fails with `HY000` "bad cbValue".

- In autocommit mode, a large object that a statement writes with SQLPutData, or reads with SQLGetData or SQLFetch, is the statement's own large object. This is true even when other statements on the same connection write or read large objects at the same time. Before, the driver kept a large-object descriptor across several round trips to the server and between calls. But the descriptor belongs to a transaction, and the transaction belongs to the connection. When another statement ended that transaction, the server gave the same descriptor number to the next large object opened. The data then went into, or came from, that large object, while every call reported success. Some applications serve several users over one connection, either from several threads or by sending each transfer in pieces and alternating between transfers. Such an application could store one user's document in another user's row, or return it to another user. Each piece is now written or read while the driver holds the connection, from opening the large object to closing it. Each piece after the first takes four more round trips to the server. SQLPutData fails when the server refuses to write a piece; before, the failure was ignored. When a piece fails because its large object is gone, the driver rolls back the transaction it began for the large object. So the other statements of the connection keep working.

- A prepared statement keeps the parameter types that the server described for it when the application drops or changes its parameters and executes it again. This applies after `SQLFreeStmt(SQL_RESET_PARAMS)`, after lowering `SQL_DESC_COUNT` or setting `SQL_DESC_TYPE` in the implementation parameter descriptor, and after SQLCopyDesc into that descriptor. Before, the driver forgot the types but did not describe the statement again. A `SQL_LONGVARBINARY` parameter for an `lo` column was then sent as binary `bytea`. The server read a value of 4 bytes as the OID of an existing large object. The new row referred to that large object, which could be another user's document, and every call reported success. A value of another length failed. After `SQL_RESET_PARAMS` on such a prepared statement, `SQL_DESC_COUNT` of the implementation parameter descriptor stays at the last parameter that the server described. It cannot be set below that parameter. Also, a statement that the driver described and the application left unfinished at `SQL_NEED_DATA` does not leave its result columns to the next statement on the handle. Before, SQLNumResultCols and SQLDescribeCol reported the old statement's columns for the next statement.

- With `UseServerSidePrepare=1`, the default, the first execution of a prepared statement with a `SQL_BINARY` or `SQL_VARBINARY` parameter for an `lo` column stores the value in a new large object. This applies to a value from a bound buffer and to a value sent with data at execution. Before, the driver sent the value as binary `bytea`. The server read a value of 4 bytes as the OID of an existing large object. So the row referred to that large object, which could be another user's document, while every call reported success. Values of other lengths failed with `22P03`. When the database has an `lo` type, the driver asks the server to describe such a statement before its first execution. The execution sends this Parse and Describe in any case. The driver sends them earlier, before it converts the parameter values. `SQLExecDirect` with server-side prepare does not ask for this description. Such a parameter for an `lo` column fails there with `42804`, as before. The `lo` type can be a domain over `oid`, as the `lo` extension's type is. In that case a `SQL_BINARY`, `SQL_VARBINARY` or `SQL_LONGVARBINARY` value sent with data at execution for an `oid` column is also stored in a new large object. This is the same as for a value from a bound buffer. Before, with `UseServerSidePrepare=1`, such a `SQL_BINARY` or `SQL_VARBINARY` value of 4 bytes was stored as the OID of an existing large object. A `SQL_LONGVARBINARY` value was stored as OID 0. With `UseServerSidePrepare=0`, a `SQL_VARBINARY` value failed with `22P02`.

- When it connects, the driver chooses its large-object type. It takes the type named `lo` that the session finds through its `search_path`. When the session does not find one, the driver takes the type of the `lo` extension, in any schema, if a superuser or the database owner owns the extension. From PostgreSQL 13 on, `lo` is a trusted extension. Any user with `CREATE` on the database can create the extension in a schema that the user owns, and then owns the extension. Before, the driver took the first type named `lo` in the catalog, from any schema. That included the temporary schema of another session, where any database user can create one. Another user's session could hold a domain named `lo` over a type other than `oid`. While it did, new connections of the ANSI driver stored the OID of a new large object in place of text sent at execution time as `SQL_WCHAR`, `SQL_WVARCHAR` or `SQL_WLONGVARCHAR`. Every call reported success. A type named `lo` in another user's schema could make the driver read a large object in place of a column's value, with the application's privileges. The driver treats a type named `lo` that is a domain over a type other than `oid` as if the type did not exist. In two cases the driver does not take a type named `lo` that is outside the `search_path`. In the first case the type is not the `lo` extension's. In the second case the type belongs to an `lo` extension whose owner is neither a superuser nor the database owner. An application that created such a type itself has to add its schema to the `search_path`, for example with `ConnSettings`. With servers before 9.1, which do not have extensions, the driver takes only the type the session finds through its `search_path`.
- `SQLTables`, `SQLColumns`, `SQLColumnPrivileges`, `SQLProcedures`, `SQLProcedureColumns` and `SQLTablePrivileges` refuse a search pattern of 512 MiB or more passed as a null-terminated string. They fail with `HY001`. Before, some of these lengths from 1 GiB up overflowed a heap buffer and crashed the application. The other lengths were ignored, so the function listed every object as if the pattern were absent.
- `SQLStatisticsW` fails with `HY009` for some table names longer than 32767 bytes in UTF-8. The driver reads such a name as an absent name. Before, the call reported success without a result. On a statement handle that had been used before, a later `SQLNumResultCols`, `SQLDescribeCol` or `SQLColAttribute` then did not return. It looped and used a full CPU core. These calls also fail with `HY000` on a statement left without SQL text. One example is a failed `SQLExecute` that follows a catalog function. Before, they did not return in that case either.
- For a statement that raises many notices, the client's work does not grow with the square of the number of notices. Before, the driver measured all the notice text stored so far for each new notice. So 40000 notices of 1000 bytes took over 10 seconds of client CPU time.
- With `Debug=1`, a long character value read with many `SQLGetData` calls is logged in full only once, when its first piece is read. A long diagnostic message is not logged whole each time `SQLGetDiagRec` returns a piece of it. Before, the debug log grew with the square of the length: one 500,000-byte value read in 4 KB pieces wrote about 247 MB of log. So a person who could store a long value or raise a long notice could fill the file system that holds the log.
- With `Debug=1`, when an application buffer does not end with a terminator, the debug log does not include the bytes after the buffer. Before, this affected a `uuid` value fetched as text. It affected an `SQLGetData` call with a buffer length of 0 after part of a value was read. It also affected a `SQL_C_WCHAR` parameter passed with its length, and `SQLGetDiagRec` with a message buffer length of 0. Such a parameter is logged by its length only.
- `SQLForeignKeys` looks up a key column name with a non-ASCII character on a server that reports a version before 8.1. It does not crash when the connection is lost during that lookup. It sends each `SET CLIENT_ENCODING` for that lookup once. Before, it sent each one four times. A hostile server, or a network attacker on a connection without `sslmode=verify-full`, could crash the application this way.
- When one bound column of a row fails to convert and a later bound column is truncated, the fetch returns the error from the column that failed. Before, it returned `SQL_SUCCESS_WITH_INFO` with `01004`, and the buffer of the failed column kept its earlier contents. Those contents were the value of the previous row, or uninitialized memory. A hostile server could make `SQLColumns` return that memory as column names. Such a row makes a block fetch fail, as any other error in the rowset does.
- With `LFConversion=1`, the Unicode driver does not crash when it reads a text value that converts to 2^31 or more UTF-16 code units. This applies to a value read as `SQL_C_WCHAR` on a connection whose client encoding is not UTF-8. In that count, a line feed without a carriage return before it counts twice. Examples are 2^30 line feeds, or about 2 GiB of text with a few line feeds. A PostgreSQL server cannot store such a value. So it comes only from a hostile server or a network attacker on a connection without `sslmode=verify-full`.
- On Linux, in a single-byte locale, the Unicode driver does not crash in `SQLGetDiagFieldW` with a null `DiagInfoPtr` and a nonzero `BufferLength`. Before, it crashed when the message text was not valid UTF-8. The driver also adds a terminator when message text of this kind fills the buffer, and when a column name for `SQLGetDescRecW` fills the buffer. A long server message that is cut in the middle of a character produces text like this. So does a hostile server.
- On a connection whose client encoding is not UTF-8, the Unicode driver refuses with `HY000` a `SQL_C_WCHAR` parameter of more than 1073741823 characters. It also refuses with `HY000` a `SQL_C_CHAR` parameter of 2147483647 bytes or more that needs conversion. Where the driver converts through a 4-byte `wchar_t`, as with glibc on Linux, it also refuses with `HY000` a `SQL_C_WCHAR` parameter of 2147483647 bytes or more once converted. Before, a wide parameter of 4 GiB or more made the driver write two zero bytes outside its copy of the value and crash the application. On Linux, a wide parameter that converts to exactly 2147483647 bytes made the driver write a zero byte 2 GiB before its copy. One example is about 1 GiB of UTF-16 in a GB18030 locale. A 4 GiB character parameter that needs conversion was sent as an empty string.
- `SQLSetDescField` with `SQL_DESC_NAME` and a `BufferLength` of 0 on an implementation parameter descriptor sets an empty name. Before, the driver read the buffer up to the next zero byte. For a name without a terminator, it read past the end of the name. It used those bytes as the parameter name it sent to the server. Before, when a length of 0 was passed with a terminated string, the driver took the whole string as the name. It is an empty name with this change.
- SQLSetPos with `SQL_UPDATE` or `SQL_DELETE`, and SQLBulkOperations with `SQL_UPDATE_BY_BOOKMARK` or `SQL_DELETE_BY_BOOKMARK`, refuse a row that was already deleted through the cursor. They return `HY109`. They also refuse a row that the driver found to be deleted by another session when it read the row again. For row number 0, SQLSetPos passes over such a row and continues with the other rows of the rowset. A deleted row keeps its place in the rowset. The driver finds a row by its `ctid` alone unless the table has `oid`s or an `int4` serial or identity column. Before this change, a new row could take the `ctid` of the deleted row once VACUUM had freed it. A second update or delete of the deleted row then changed or deleted the new row and returned success. This happened even when the cursor's query did not select the new row. One case is not fixed: another session deletes a row, and a new row takes its `ctid` before the driver reads the row again. That new row is still changed or deleted in this way.
- After a fetch on a cursor returns `SQL_ERROR`, SQLSetPos fails until the next fetch. It fails with `HY107` for a row number, and with `HY109` "No rowset for the bulk operation" for row number 0. `SQL_ADD` still works. A fetch can fail while it reads the rows. This happens when the driver cannot read a row of a keyset-driven cursor again or cannot convert a value to the bound C type. Before this change, such a fetch had already moved the cursor to the new rowset. The application still showed the rows of the previous rowset. A following SQLSetPos `SQL_DELETE` or `SQL_UPDATE` with the row number of one of those rows changed the row with that number in the new rowset, and returned success. Another database user could make the fetch fail. Such a user can change a value in the table so that an expression in the select list fails or the value does not fit the bound type. After a fetch that could not read a row of a keyset-driven cursor again, SQLGetData reports that the cursor does not have a current row.
- With `UseDeclareFetch=1`, a rollback to a savepoint undoes in the cursor only the positioned updates and deletes made after the savepoint. Before this change, the rollback was wrong when a row was updated through the cursor before the savepoint and again after it. The rollback dropped the kept update and left the undone one. So the cursor showed the undone value with the `ctid` of the aborted row version. A later SQLSetPos `SQL_DELETE` or `SQL_UPDATE` of that row by its `ctid` did not affect any row. Or, once VACUUM had given the `ctid` to another row, it deleted or changed that row. This happened even when the cursor's query did not select that row. A rollback of a delete also dropped earlier updates of the row.
- With `UseDeclareFetch=1`, a rollback undoes in the cursor only the positioned updates and deletes of the transaction it rolls back. Before this change, the driver kept its record of committed updates and deletes after the commit. A later failed transaction then changed the cursor. One example is a positioned update whose COMMIT failed on a deferred constraint. Such a transaction put a committed delete back into the cursor with the row's old `ctid`. It also gave a committed update back its old `ctid`. Once VACUUM had given that `ctid` to another row, the cursor showed that row. A positioned delete or update of it then deleted or changed it. This happened even when the cursor's query did not select that row.
- SQLSetPos with `SQL_UPDATE` or `SQL_ADD`, and SQLBulkOperations with `SQL_UPDATE_BY_BOOKMARK` or `SQL_ADD`, write NULL for a column whose indicator holds `SQL_NULL_DATA`. This applies to an indicator that is bound separately from the column's length with SQLSetDescRec or SQLSetDescField. Before this change, the driver read only the length. So in place of the NULL it wrote what the column's buffer held, such as the value of the row fetched earlier into it. An application that writes back a rowset could put another row's value into a row whose column was NULL. That value can be another user's. The indicator is read as an input for these operations, as ODBC specifies. So an application that puts a value into a column fetched as NULL must also set the indicator. Columns bound with SQLBindCol are not affected.
- A rollback does not crash the application in the following case. SQLSetPos changed a row of one result of a batch, and SQLMoreResults then moved to the next result in the same transaction. Before this change, either of two things could cause the crash: a later statement on the connection failed, such as an INSERT of a duplicate key, or the transaction was rolled back. Either one made the driver undo the change in the result that SQLMoreResults had moved away from. The driver used table information that SQLMoreResults had already freed, and the process crashed on a NULL pointer. With this change, the driver drops the record of positioned changes of the results that SQLMoreResults leaves. So a rollback does not read those rows again from the server.
- SQLSetPos `SQL_UPDATE` or `SQL_DELETE`, and SQLBulkOperations `SQL_UPDATE_BY_BOOKMARK` or `SQL_DELETE_BY_BOOKMARK`, send a statement for a row. When that statement changes more than one row, the driver rolls the change back. The call fails with `HY000` "the positioned statement changed more than one row", and the message says what was rolled back. This happens when the cursor reads a view whose `ctid` column is the same for several rows, such as a view over a partitioned table. Before this change, the call failed too, but the change stayed. In autocommit mode the change was committed. In the application's transaction, the commit of that transaction kept the change. So a user who deleted their own row through such a view also deleted other users' rows. The driver rolls back to the savepoint of the call. Without a savepoint, it rolls back the transaction, as it does when the server rejects a statement. With `Protocol=7.4-0`, the driver leaves the application's transaction to the application. So the change stays in that transaction until the application rolls back. With `UseServerSidePrepare=0`, the update that SQLSetPos and SQLBulkOperations send is part of the transaction, even when it is the transaction's first statement. Before this change, the server committed it separately from the transaction.
- In autocommit mode, SQLSetPos and SQLBulkOperations turn autocommit off for the connection while they write their rows. Before this change, the application could run a statement on another statement handle of the connection in that time. That statement joined the transaction of SQLSetPos or SQLBulkOperations, although the connection reported autocommit as on. It was rolled back although it had returned success. This happened in three ways. First, while the operation waited for data at execution, a statement on another handle ran in the transaction. With this change, SQLExecute and SQLExecDirect on another handle fail with `HY010` "another statement on the connection is waiting for data in SQLSetPos or SQLBulkOperations". SQLSetPos and SQLBulkOperations writes on another handle fail in the same way. They fail until the operation is done or cancelled. So a value that the end user sends, such as one too long for its column, does not roll back the application's other writes. Second, on a connection shared between threads, a statement on another thread could run in the operation's transaction. With this change, the operation holds the connection for that time, and the other thread waits. Third, SQLBulkOperations with `SQL_UPDATE_BY_BOOKMARK` or `SQL_DELETE_BY_BOOKMARK` failed with `HY092` "bookmark isn't specified" when the application had not bound a bookmark column. Autocommit then stayed off. Later statements on the connection returned success, were not committed, and were rolled back at disconnect. With this change, SQLBulkOperations checks the bookmark before it turns autocommit off.
- On Windows, operations on a connection fail when its distributed transaction has been aborted and the connection is still enlisted in it. This applies when the transaction is aborted before it is prepared, and when its prepare or single-phase commit fails. The error is `HY000` "The distributed transaction that the connection is enlisted in was aborted. Unenlist the connection or enlist it in another transaction first." This covers statements, `SQLSetPos` with `SQL_DELETE`, and reading or writing large objects. The abort can come from MSDTC without a request from the application, for example because the transaction timed out. It can also come from the application. An application that aborts the transaction itself and continues to use the connection without unenlisting it also gets this error. The connection works again after the application unenlists it (`SQLSetConnectAttr` with `SQL_ATTR_ENLIST_IN_DTC` and a null pointer), enlists it in another transaction, or disconnects. Before this change, the driver put the connection back into autocommit mode. The statements that the application then executed for the aborted transaction succeeded and were committed one by one. The statements before the abort were rolled back. Another database user who can lock a table that the application reads in the transaction could choose when this happened.
- On Windows, the recovery of MSDTC transactions through `pgxalib` skips a prepared transaction whose name has an empty part before the `-`, such as `-` or `-ab`. It treats such a name as not one of its own. Before this change, it gave MSDTC such a name as a transaction ID with an empty global transaction ID. When MSDTC then rolled back or committed that ID, `pgxalib` built the transaction name in uninitialized stack memory of the MSDTC service. It sent bytes of that memory to the server as part of the name. A series of such names wrote bytes past the end of a stack buffer. A hostile server could send such names. So could someone on the network who poses as the server on a connection without `sslmode=verify-full`. An ordinary database role can prepare a transaction named `-`.
- On Windows, the recovery of MSDTC transactions through `pgxalib` asks the server only for the prepared transactions whose names have the form that `pgxalib` gives them. Before this change, it read the names of all prepared transactions of the cluster. A single name that the server could not convert to the client encoding of the recovery connection failed the whole query. Recovery then failed with `XAER_RMERR` and did not list any of the application's transactions left in doubt. Those transactions stayed prepared and kept their locks. Any role that can connect to a database of the cluster could cause this with one prepared transaction in any database. This happened, for example, when the recovery connected to a `WIN1252`, `WIN1250` or `EUC_JP` database and the Unicode driver was used. It also happened when the recovery connected to a `UTF8` database and the ANSI driver was used with the `WIN1252` client encoding.
- On Windows, the recovery of MSDTC transactions through `pgxalib` fails with `XAER_RMERR` whenever it cannot connect to the server, so that MSDTC tries again. Before this change, when the connection failed for almost any reason, it reported an empty list of prepared transactions. This happened, for example, when all connection slots were taken, when the server was down or refused the connection, or when the login failed. The transactions left in doubt then stayed prepared on the server and kept their locks, and MSDTC could stop resolving them. Another database role could cause this by holding all connection slots for ordinary users while recovery ran. With credentials that have become invalid, MSDTC now keeps retrying the recovery.
- On Windows, the driver creates and checks its debug and communication log files as the user that the process runs as. It does so even when the calling thread impersonates a client, as in a service that makes ODBC calls for its clients. Before this change, a log file was created with a client as its owner when that client's request was the first to write to the log. The file stays open for the whole process. So that client could read the statements that the driver logged for every other client of the service, and with `Debug` also the fetched values. That client could also change the log. This needed `Debug` or `CommLog` switched on and a log folder, set with `Logdir`, in which clients can create files. The user that the process runs as needs write access to the log folder. When the thread cannot stop impersonating, the driver does not write a log. When the thread cannot impersonate the client again after the open, the driver ends the process. Otherwise the thread would continue with the rights of the process. On other platforms, the driver does not open a log file while the effective user of the process differs from its real user. That is the case in a service that switches to the user of each client with `seteuid()`, or in a setuid program. In that case logging stays off.
- On Windows, the driver and `pgxalib` do not wait when they open a log file that another user created beforehand and holds an oplock on. The log goes to the next place the code tries, or is not written. For the driver's logs, the next place is the home directory. Before this change, the open waited for as long as that user kept the oplock, with the log lock held. So the application hung at its first log line. The other threads that log, and every new connection, waited as well. With `MsdtcLog`, the MSDTC service stopped committing, rolling back and recovering transactions through `pgxalib`. This needed logging switched on and a log folder in which other users can create files. A program that holds an oplock on the application's own log file, such as a virus scanner, now also sends the log to the next place. The driver, its setup library and `pgxalib` link `ntdll.dll`.

## 18.00.0009

This release fixes the following vulnerabilities. All releases before 18.00.0009 are affected unless an entry gives a narrower range.

- SQL injection through values the driver puts into SQL text (CVE-2026-149018, [GHSA-h27x-2q3q-8qpr](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-h27x-2q3q-8qpr), CVSS 3.1 8.1 High)
- Regressions in the fixes released in 18.00.0007 and 18.00.0008 (CVE-2026-149019, [GHSA-hc73-gc9f-2gmm](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-hc73-gc9f-2gmm), CVSS 3.1 8.1 High)
- Positioned writes and catalog results go to another user's objects (CVE-2026-149020, [GHSA-w9vc-3m7h-7jr5](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-w9vc-3m7h-7jr5), CVSS 3.1 7.1 High)

Fixes:

- With `UseServerSidePrepare=0`, a binary parameter bound as `SQL_VARBINARY` or `SQL_BINARY` into an `lo` column is stored as a large object, both with data at execution and with a bound buffer. Before, the driver sent the bytes as `bytea` and the statement failed with `22P02` "invalid input syntax for type oid". To find the target type, the driver asks the server to describe a statement that has a `SQL_BINARY` or `SQL_VARBINARY` parameter of unknown type, whatever its target column, when the database has an `lo` type. That adds two round trips to the server (Parse, then Describe) before the statement runs, as for a `SQL_LONGVARBINARY` parameter. A query with more than one command is not described for these types: a `SQL_BINARY` or `SQL_VARBINARY` parameter in it is sent as `bytea`, and into an `lo` column it fails with `22P02`. When the server rejects the describe with `42P18` because it cannot determine a parameter type, for example for `SELECT ? IS NULL`, the driver runs the statement with the parameter sent as `bytea`. Any other error from the describe fails the statement, and so does `42P18` when the statement is also described for another parameter, such as a `SQL_LONGVARBINARY` one. A server that rejects a statement aborts the transaction it is in, so inside a transaction the driver describes only with statement-level rollback (`Protocol=7.4-2`, the default). With `Protocol=7.4-0` or `7.4-1`, the driver does not describe a statement that runs in a transaction, including the first statement with autocommit off, which opens the transaction. A `SQL_BINARY` or `SQL_VARBINARY` parameter into an `lo` column fails there with `22P02`, as before. For an `oid` target, when `lo` is a domain over `oid`, a bound buffer is stored as a large object, as for `SQL_LONGVARBINARY`, with `UseServerSidePrepare=0` and with `UseServerSidePrepare=1`; a value sent with data at execution fails with `22P02` ([#262](https://github.com/postgresql-interfaces/psqlodbc/issues/262)).
- A parameter type that the server described for one statement was kept for the next statement prepared or executed directly on the same statement handle. When the application did not reset the parameter bindings in between, the next statement used the old type and did not ask the server for its own. A binary parameter for an `lo` column followed by one for a `bytea` column sent a large object to the `bytea` column: the statement failed with `42804` "column is of type bytea but expression is of type lo" and the new large object was left behind. In the other order, the driver sent the bytes as `bytea` to the `lo` column: the statement failed with `22P02` "invalid input syntax for type oid" and stored no row. The same happens with `SQL_LONGVARBINARY` parameters in 18.00.0008. A new statement on the handle starts with the parameter types unknown.
- SQLColAttribute with field 1212 (`SQL_CA_SS_COLUMN_KEY`) on a result from more than one table no longer leaves a statement behind for every table but the last. MSDASQL asks for that field for every updatable ADO recordset, so an application that opened many of them on joins over one connection ran out of statements, and every new statement on the connection failed. This happened when the driver parses the statement itself (`Parse=1`), and since 13.00.0000 ([#259](https://github.com/postgresql-interfaces/psqlodbc/issues/259)).
- With the `BIG5` client encoding and a database in `EUC_TW` or `MULE_INTERNAL`, a quote after a BIG5 lead byte no longer ends the literal it is in. The driver took such a quote as a character of its own and doubled it, but the server takes the lead byte and the quote as one character, so the second quote ended the literal and the rest of the value ran as SQL. This affected parameter values the driver writes into the statement itself (with `UseServerSidePrepare=0`, `UseDeclareFetch=1`, or a static or keyset-driven cursor), name arguments of catalog functions such as SQLTables and SQLPrimaryKeys, and statement text scanned for parameter markers. The 18.00.0007 note that the server rejects such input does not hold for these database encodings. A parameter value, or a catalog name argument, that ends inside a multibyte character of the client encoding now fails with `HY000`, and SQLSetCursorName refuses such a cursor name with `34000`. A catalog name is checked up to its first NUL byte. When the driver itself cuts a name that is too long for it inside a character, it leaves that character out.
- With `UseDeclareFetch=1`, adding a row with SQLBulkOperations or SQLSetPos (`SQL_ADD`) after a backward scroll has failed with "the cursor moved an unexpected number of rows" no longer writes past the end of the driver's keyset. The failed scroll left the driver taking the requested rowset size as the size of its row cache, and the key of the added row was written outside the memory allocated for the keys. A view owner whose view has a volatile filter, or a server that shortens a MOVE reply, could cause the failure, and could choose part of the bytes written. This happened since 18.00.0007.
- SQLDriverConnect always terminates the completed connection string with a NUL when it does not fit the application's buffer. When the last byte that fit was a `;`, the string was returned without a terminator. The application and the driver's debug log then read past the buffer, and on unixODBC a Unicode application using the ANSI driver had bytes written past its buffer by the driver manager's conversion. A user who can choose the length of their own password could aim for that position. A string cut exactly after a `;` now also loses that last attribute, because the buffer has no room for its terminator. SQLDriverConnectW with a buffer of exactly the length of the completed string reports the whole length; before, it reported the length of the cut string. This happened again since 18.00.0008.
- A batched INSERT executed with a parameter array is folded into one multi-row INSERT only when its VALUES keyword is followed directly by the tuple and the tuple ends the statement, outside any ODBC escape. For a statement with the word `values` used as a name, as in `INSERT INTO archive SELECT id, values FROM readings WHERE sensor = {fn LCASE(?)}`, or with an `{fn ...}` escape standing as the whole tuple, the driver cut each row's text at offsets taken from the escape's arguments. A long bound value was cut inside its literal, and the next row's value ran as SQL, without any quote in the value. When the escape drops its argument, as `{fn CURDATE(?)}` does, the driver read past the statement and could crash. An escape after the tuple, as in `VALUES (?) {fn NOW()}`, was silently dropped from the folded statement. These statements now go to the server one row at a time, as with `BatchSize=1`. This happened since 18.00.0008.
- On Windows, the commit of an MSDTC transaction returns "aborted" when one of its enlisted connections lost its session and the application disconnected it before committing. The driver accepted MSDTC's prepare request for that connection but never voted, so the commit did not return, and the other participants stayed prepared and kept their locks. A reset of the TCP connection, a server restart or `pg_terminate_backend()` was enough to cause it. The driver also votes no when it has no connection on which to prepare the transaction for another reason. This happened since 18.00.0008.
- On Linux and other non-Windows platforms, the ANSI driver reads a connection string in the code set of the application's locale also when the name of the locale does not give it, as for glibc's `zh_TW` (BIG5) and `zh_HK` (BIG5-HKSCS), or gives one that PostgreSQL does not know, as `zh_HK.BIG5-HKSCS` does. In such a locale the driver read the connection string as single-byte text, so a Big5 character whose second byte is `}` ended a braced value, such as a password, and the rest of the value was parsed as further keywords such as `Servername`, `UID` or `ConnSettings`. The refusal of such values added in 18.00.0007 (CVE-2026-136507) therefore did not work in these locales; the connection string now fails with "Connection string parse error". For this the driver looks at `LC_ALL`, `LC_CTYPE` and `LANG` only when the application's locale is `C` or `POSIX`. `PGCLIENTENCODING` still overrides the locale, and the client encoding that the driver sets is unchanged.
- SQLDriverConnect and SQLDriverConnectW refuse a connection string that ends inside a braced value with "Connection string parse error", also when that value is the last one. The driver reads the string only up to its first NUL byte, so a NUL inside a braced value, for example in a password that an end user typed, made that value the last one, and every keyword after it was dropped without an error. A wrong password with a NUL could then log in without the `UID`, `Servername` or `SSLmode` that the application wrote after it, for example as the operating system user through peer authentication, or without TLS. The 18.00.0007 fix for unclosed braced values (CVE-2026-136507) did not check the last value. A last value with text after its closing brace, such as `PWD={abc}x`, is refused in the same way, as it already was in any other position. This includes white space, such as a blank or the newline at the end of a connection string read from a file: the driver passed `PWD={abc} ` on with its braces and the blank, so the password sent was `{abc} ` and not `abc`. On Windows the driver manager removes that white space before the driver reads the string, so there the connection is made.
- The driver escapes parameter values it writes into the statement, and name arguments of catalog functions such as SQLTables and SQLPrimaryKeys, in the client encoding that the session has when the statement is sent. Before, it used the encoding set when the connection was made, also after `SET client_encoding`, `RESET ALL`, `DISCARD ALL`, `set_config()` or a rollback had changed it. With `standard_conforming_strings` off, a session that started in GBK, BIG5, UHC or GB18030 and was switched to UTF8 had a backslash in a value taken as the second byte of a character and left undoubled, so the value ended its literal and the rest of it ran as SQL. The scanning of statement text, for parameter markers and by the parser (`Parse=1`), follows the session's encoding in the same way. With `UseDeclareFetch=1`, a cursor name set with SQLSetCursorName is checked again in that encoding when the driver writes it into the DECLARE of a query, and the query fails with `34000` "Cursor name ends with an incomplete multibyte character" when the name ends inside a character. The conversion of character data and the column sizes the driver reports still go by the encoding set at connection time.
- An escape string constant `E'...'` keeps its backslash escapes for the driver after a doubled quote (`''`) and after a quote that continues the constant on a new line, as it does for the server. The driver took the second quote for the start of a new, ordinary constant and ended it at the next `\'`, so it read the rest of the constant as SQL: it substituted a parameter value for a `?`, rewrote an ODBC escape such as `{fn convert(...)}`, or counted parameter markers there. In an application that builds `E'...'` constants with backslash escaping, text that an end user supplied after such a point could run as SQL. The 18.00.0007 fix for where an `E'...'` constant starts (CVE-2026-136502) did not cover this. A `--` comment between the parts is read in the client encoding: with `BIG5`, a lead byte before the newline does not end the comment, as it does not for the server. The white space and `--` comments between the parts of a continued constant are sent to the server as they are: with `LFConversion=1`, the default on Windows, a CR LF pair there is no longer turned into LF.
- `{fn convert(x, type)}` puts `x` between quotes only when all of `x` is a numeric literal, such as `7`, `-7` or `-1.5e1`. Before, the driver added the quotes whenever `x` started with a digit or a minus sign, and decided this after it had substituted the parameters. For `{fn convert(-?, SQL_INTEGER)}` the quotes then ended the quoting of the bound value, and the value ran as SQL, when the driver puts parameter values into the statement itself (with a parameter array, `UseDeclareFetch=1` or `UseServerSidePrepare=0`). Every other first argument is sent as `(x)::type`, so expressions such as `1 || 'a'`, or `-?` with a negative value, now work. Unquoted dates and times, which ODBC does not allow there, change too: `{fn convert(2001-01-01, SQL_VARCHAR)}` gives `1999`, the result of the subtraction, and `{fn convert(2001-01-01, SQL_TYPE_DATE)}` fails on the server. Write them as quoted literals or as `{d '...'}`.
- `SELECT @@IDENTITY` returns NULL after an INSERT whose table name the driver cannot read to its end, such as `app._orders`, `app . orders`, `app/**/.orders` or `U&"app".orders`. The driver took the part before the dot as the name of the table, and the rewrite then copied the column default of whatever table of that name was on the search path into the query it sent. Another database user who can create such a table could have a function of their own run as the application. The 18.00.0007 fix for table names the driver cannot fold (CVE-2026-136501) did not cover names it cannot read. The rewrite also runs a column default only when it is exactly `nextval('name'::regclass)`, the form the server shows for a serial column. For any other default it asks `pg_get_serial_sequence()`, which returns NULL unless the sequence belongs to the column. An INSERT with a comment directly after the table name, as in `INSERT INTO t/* c */ VALUES (...)`, now gives NULL as well.
- The driver's per-connection cache of table information is used for a table name only while the name refers to the same table, and while the table has no children if the cache says it has none. Before, the cache matched by schema and table name alone, and only a DROP TABLE or ALTER TABLE sent on the same connection emptied it. After another session dropped or renamed a table, a new table of the same name got the cached information of the old one: `SELECT @@IDENTITY` ran the column default of the old table, which its owner could have written to call a function of their own, as the application. After a partition or an inheritance child was added to a table, SQLSetPos `SQL_UPDATE` and `SQL_DELETE` found the row by `ctid` alone and could change or delete a row of a child at the same `ctid`. For a schema-qualified name the check sends one catalog query each time the cache has an entry for the name. A cursor opened before the child was added, and a lookup by the table OID that the server reports for a result column, can still use the cached information.
- When the driver puts parameter values into a procedure call itself (with `UseServerSidePrepare=0`, or with a parameter array on a forward-only, read-only statement), it removes one comma for each output parameter that it leaves out: the comma in front of the parameter, or the comma after it when the parameter comes first. It searched the text it had built backwards for a comma, and a comma at the end of a `--` comment was taken for it. Cutting the text there also removed the newline that ends the comment, so the next bound value started inside the comment, and the rest of a value with a newline in it ran as SQL. The comma is replaced by a blank, so the statement sent has `f('a'  )` where it had `f('a')`. A comment between the comma and an output parameter, and a comment between an output parameter that comes first and the comma after it, as in `{call f(? /* out */, ?)}`, gave a syntax error and now work.
- A function name in an `{fn ...}` escape that the driver does not map to another function reaches the server whole. The driver cut the name to 64 bytes, while the server takes a schema-qualified name of up to 127 bytes, so a longer name could call another function: one that another database user with `CREATE` on the schema had created under the cut name, and that then ran as the application.
- With `FetchRefcursors=1`, a refcursor name too long for the FETCH command that the driver builds for it fails with `34000` "Refcursor name is too long", and the name is not kept on the statement. Such a name failed with a syntax error, but stayed on the statement, and with `UseDeclareFetch=1` the next query on the handle declared its cursor under it. A name of about 4 KB cut that DECLARE inside its quotes, so a double quote in a bound parameter value ended the name and the rest of the value ran as SQL. At the default `Fetch=100` a name of up to 112 bytes still works, and also with a large row array size, where the FETCH commands that read the later rows cut such a name and failed with "unterminated quoted identifier".
- A cursor on a statement whose `FROM` clause calls a function written with its schema or in double quotes, such as `public.f(1)` or `"f"(1)`, or in `ROWS FROM (...)`, is read-only, as one on `f(1)` already was. The driver's statement parser took such a function for a table of that name. It also missed the comma after a `)` or after a schema-qualified name, and took the next `FROM` item for an alias. With `FROM public.f(1), t`, SQLSetPos and SQLBulkOperations then wrote to a table named `public.f`, if another database user had created one, at the position of the row fetched from `t`, and that user's trigger ran as the application. The 18.00.0007 fix for `FROM ONLY` and `FROM LATERAL` (CVE-2026-136501) did not cover this. A cursor on `FROM public.t, f(1)`, which was updatable only because the comma was missed, is now read-only, as one on `FROM t, f(1)` already was. A cursor opened for update on `FROM public.t1, public.t2` is read-only as well, where it failed with `column reference "ctid" is ambiguous`.
- A cursor whose select list or `FROM` clause has an identifier with Unicode escapes, such as `SELECT id, note FROM U&"items"`, is read-only. The driver's statement parser split `U&"items"` into a table named `u`, the operator `&` and a name it dropped. If another database user had created a table `u` with the same column names on the search path, SQLSetPos and SQLBulkOperations wrote to that table at the position of the row fetched from `items`, and that user's trigger ran as the application. The driver does not decode the escapes, so it does not know which table or column such a name refers to. A `U&"..."` name in the `WHERE` or `ORDER BY` clause leaves a cursor updatable.
- The driver's statement parser ends a dollar-quoted constant, such as `$v$text$v$`, at the end of its closing delimiter. It stopped on the last `$` of that delimiter in most cases and took it for the start of another dollar quote, so the text of a later, correctly quoted constant was read as SQL. In an application that writes values into its SELECT as constants, an end user who chose such a value could name the table that SQLSetPos `SQL_DELETE` and `SQL_UPDATE` then wrote to, at the position of the fetched row. A `$` opens a dollar quote for the parser only as the start of a well-formed tag, as for the server, so the `$` of `$1` is not taken for one. Statements with dollar-quoted constants that gave a read-only cursor because of this can now be updatable.
- The driver's statement parser takes an array constructor such as `ARRAY[a, b]` in the select list for one column, whatever commas are between its brackets. It split the column at each comma, and paired every later column of the result with the one before it. SQLSetPos and SQLBulkOperations then stored a bound value in another column of the table than the bound one, and returned `SQL_SUCCESS`. With `Parse=1`, SQLDescribeCol and SQLColAttribute reported the type of the column before, so an application that sized an `SQL_C_DEFAULT` buffer from that description had bytes written past it by SQLFetch. A cursor whose table has a column alias list, as in `FROM t x(k, c)`, is read-only for the same reason: the list renames the columns of the table in order, and the driver paired a name of the select list with the column of that name. With `Parse=1` such a statement is described from the server's result.
- The driver's statement parser counts an empty string constant, `''` or `$$$$`, in the select list as a column of the result. It left the constant out, and paired every later column of the result with the one before it. SQLSetPos and SQLBulkOperations then stored a bound value in another column of the table than the bound one, so in an application that writes an end user's text into the select list as a constant, that user could leave the text empty and change a column they were not meant to edit. With `Parse=1`, SQLDescribeCol and SQLColAttribute reported the type of the column after the bound one, so an application that sized an `SQL_C_DEFAULT` buffer from that description had bytes written past it by SQLFetch.
- The queries the driver builds for its catalog functions, for updatable cursors and for re-reading a row of a keyset-driven cursor name an operator or function with the schema `pg_catalog` where `pg_catalog` has none for the exact argument types. Without the schema, the server preferred an operator or function with those types in another schema of the search path, also with the default search path, which searches `pg_catalog` first, so another database user who can create objects in such a schema could have code of their own run with the rights of the application's role. This covered `LIKE` in SQLTables, SQLColumns, SQLColumnPrivileges, SQLTablePrivileges, SQLProcedures and SQLProcedureColumns with a name pattern; `prorettype = 0` in every SQLProcedures; `pg_get_indexdef()` in SQLStatistics on a table with an expression index; `array_lower()` and `array_upper()` in SQLForeignKeys; the `oid = '...'::regclass` lookup of an unqualified table name for an updatable cursor, `SELECT @@IDENTITY` or `Parse=1`; and `currtid2()` in SQLSetPos `SQL_REFRESH` and in the other re-reads of a row of a keyset-driven cursor. The 18.00.0007 fix for the comparison of an oid with an integer (CVE-2026-136506) did not cover these. An operator or function for which `pg_catalog` has an exact match, such as `=` for two oids, is taken from `pg_catalog` with the default search path, and the driver's queries name such operators and functions with the schema in some places and without it in others. A search path that lists `pg_catalog` after a schema in which other users can create objects is not protected. Function names in `{fn ...}` escapes are still sent without a schema.
- SQLPrimaryKeys, SQLStatistics and SQLForeignKeys called without a schema name describe the table of that name in the schema that is current when they are called. The driver kept the name of the current schema from the first catalog call on the connection, and noticed only a later `SET ... search_path` sent as a statement of its own. After `SET ROLE`, `set_config()`, `RESET`, `DISCARD ALL`, or a rollback that undid a `SET`, these functions described a table of the same name in the schema that was current before, which another database user may own, and returned its key, index or foreign key columns for the application's table. The 18.00.0007 fix for the cached current schema (CVE-2026-136501) did not cover these three functions, although its note lists SQLStatistics. The driver asks the server for the current schema at each call that needs its name, and for these three functions the server compares with `current_schema()` itself. SQLForeignKeys with an empty string as schema name answers for the current schema, as SQLPrimaryKeys and SQLStatistics do; before, it found no rows.
- When a catalog function of the ANSI driver finds no rows, it searches again with the schema and object names in lower case only when no object exists under the names given. SQLTables, SQLPrimaryKeys and SQLColumns, in the ANSI and the Unicode driver, search the `public` schema in place of the schema named after the user only on the same condition. SQLColumns, SQLColumnPrivileges and SQLProcedureColumns of the ANSI driver search again with the column name in lower case also when the table or procedure exists, with the schema and table or procedure names given, so they can return a column or parameter of that object whose name is the lower-case form of the one asked for. An object that exists also gives no rows when it has no primary key, index, foreign key or column of the name asked for, when SQLTables is asked for another table type, when SQLTablePrivileges is asked about a sequence, or when a function has no parameters; a schema gives none when it holds no tables or functions. The second search then answered for another object, which another database user with `CREATE` on the schema could create: for `"LEDGER"`, a table without a key, SQLPrimaryKeys returned the key of a table `ledger`. This affected SQLTables, SQLColumns, SQLStatistics, SQLPrimaryKeys, SQLForeignKeys, SQLColumnPrivileges, SQLTablePrivileges, SQLProcedures and SQLProcedureColumns. To find out whether the object exists, the driver sends one more catalog query when the first search finds no rows and a name would be folded or `public` searched. SQLSpecialColumns does not search again: it fails for a table that does not exist, and for an existing upper-case table without a key it returns an empty result, where it failed with `07009` "table does not exist".
- The catalog functions keep a schema, table or column name whole when it takes more than 64 bytes in the client encoding. The server limits a name to 63 bytes in the encoding of the database, but the driver holds names in the client encoding, which is always UTF-8 for the Unicode driver, where a name from a database in a single-byte encoding such as WIN1251 or LATIN9 can take up to 4 times as many bytes. The driver cut such names to 64 bytes. SQLForeignKeys and SQLStatistics then asked about the schema that the cut name named, which another database user with `CREATE` on the database could create, and reported that schema's tables and keys. SQLPrimaryKeys failed with `22018` for such a schema, and SQLTables and SQLColumns cut a name of more than 127 bytes. SQLForeignKeys and SQLStatistics fail with `HY090` "The schema name is too long" for a schema name of more than 253 bytes, which no schema can have.
- SQLSetPos `SQL_UPDATE` and `SQL_DELETE` on a row of a partition or an inheritance child look up the name of the child for every row, and check each time that it is a descendant of the cursor's table. The driver kept the name it found for the first row of a child for the rest of the statement. When the child was renamed, detached or dropped while the cursor was open, a later positioned update or delete went to whatever relation had taken the old name since: another database user with `CREATE` on the schema could put a view or a table there, whose trigger then ran as the application. The driver sends that catalog query for each positioned update or delete of a child's row, not only for the first row of each child. When the cursor's table has a child or partition, and another session has dropped it and created another under its name, a positioned update or delete of a row fails with `HY000` "The table of the row was not found among the cursor's table and its descendants".
- SQLColAttribute with field 1212 (`SQL_CA_SS_COLUMN_KEY`) returns the 1 or 0 that the driver works out from the primary keys of the result's tables on platforms where `char` is unsigned, such as Linux on ARM. There the driver kept its "not yet known" value of -1 in a `char`, read it back as 255, and returned 255 without looking up the primary keys.
- With the `SHIFT_JIS_2004` client encoding and a database in `UTF8`, the driver refuses with `HY000` a value that holds the character 0x81 0x5F, which the server converts to an ASCII backslash. A bound parameter value that the driver writes into the statement itself while `standard_conforming_strings` is off fails with "The parameter value has a character that the server converts to a backslash". A name argument of a catalog function fails with "A name argument has a character that the server converts to a backslash" whatever `standard_conforming_strings` is set to, because a search pattern goes to `LIKE`, which takes a backslash as its escape character. The driver read the two bytes as one character and did not double them, so the backslash escaped the next character of the value. A value was read as other text, and a quote after the character failed with `22P06`; with `backslash_quote` on, the quote that the driver doubled ended the literal, and the rest of the value ran as SQL. With `standard_conforming_strings` on, a parameter value with the character is accepted. Under `SJIS`, whose conversion makes 0x81 0x5F a full-width backslash, it is accepted either way.

## 18.00.0008

This release fixes the following vulnerabilities. All releases before 18.00.0008 are affected.

- Another local user can read the driver's log files or make it write into the victim's own files (incomplete fix for CVE-2026-120066) (CVE-2026-138404, [GHSA-g696-gg8r-7j45](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-g696-gg8r-7j45), CVSS 3.1 6.3 Medium)
- Debug log records the database password under several spellings of the keyword, and the length of masked passwords (CVE-2026-138405, [GHSA-vj88-7qrf-48fg](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-vj88-7qrf-48fg), CVSS 3.1 5.0 Medium)
- Another local user's pgenlist.dll runs in the application (CVE-2026-138406, [GHSA-xqhj-2prq-g662](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-xqhj-2prq-g662), CVSS 3.1 7.3 High)

Behavior changes:

- A COMMIT that fails is reported as an error. Before, a COMMIT rejected by a deferred constraint, or answered with `ROLLBACK` because the transaction had already failed, could be reported as success and the work was lost without a diagnostic. SQLEndTran, SQLSetConnectAttr with `SQL_ATTR_AUTOCOMMIT` or `SQL_ATTR_TXN_ISOLATION` (both commit the open transaction), SQLSetPos and SQLBulkOperations, and statements whose implicit commit fails now return `SQL_ERROR`. With `UseDeclareFetch=1` in autocommit mode, a fetch that reaches the end of the result and whose commit fails returns `SQL_ERROR` instead of `SQL_NO_DATA`.
- SQLEndTran with `SQL_COMMIT`, and switching to `SQL_AUTOCOMMIT_ON`, fail with `08S01` on a connection the driver has found to be lost, even when no transaction was open. Before, they returned `SQL_SUCCESS` although the server had rolled the transaction back. `SQL_ROLLBACK` still succeeds.
- `SQL_ATTR_QUERY_TIMEOUT` stays in effect after a rollback. The driver sends `SET statement_timeout` only when the value changes, and a rollback undid the server's setting while the driver still took it as set, so the timeout silently stopped working. The timeout now also applies to the UPDATE, DELETE and INSERT statements that SQLSetPos and SQLBulkOperations run, which ran without a timeout and left the session's timeout at 0. A query that ran past its timeout without being cancelled before can now be cancelled with `57014`.
- In autocommit mode, reading a large object runs in a transaction of the driver's own. When opening the object fails, the driver now rolls that transaction back, where later queries on the connection failed with `25P02`. When the application reads only part of an object and then closes or frees the statement, the driver now commits the transaction; before, it stayed open and later work on the connection was lost at disconnect.
- With statement-level rollback (`Protocol=7.4-2`), a positioned UPDATE or DELETE on a partitioned or inherited table is counted as a write. Before, the read-only lookup that precedes it made the driver skip the next SAVEPOINT, so a failure in the next statement rolled back the whole transaction instead of that statement.
- With statement-level rollback (`Protocol=7.4-2`) inside a transaction, a failing statement or call rolls back only itself in two cases where it rolled back the whole transaction without telling the application: when the call just before it only read, such as a catalog function, a fetch on a keyset-driven cursor or a FETCH with `UseDeclareFetch=1`, and when a catalog function (SQLTables, SQLColumns, SQLSpecialColumns, SQLStatistics, SQLPrimaryKeys) or a SQLSetPos or SQLBulkOperations write itself fails. The driver now sets its SAVEPOINT in front of these as in front of any other statement. That sends one more round trip for each call that follows a read-only call, and for each such catalog call or positioned write, inside a transaction. In autocommit mode, for the first statement of a transaction, and with `Protocol=7.4-1` or `7.4-0`, the behaviour is unchanged.
- With `FetchRefcursors=1`, a COMMIT or ROLLBACK now clears the cursors of every refcursor result, not only the first. Before, closing the statement in the next transaction sent a CLOSE for a cursor the server had already closed, which aborted that transaction.
- Positioned operations on a table that has inheritance children or partitions look a row up by both `ctid` and `tableoid`. Before, a positioned refresh, SQLSetPos `SQL_DELETE` and the existence check matched rows of the children at the same `ctid`, and a positioned delete on a parent row could also delete a child's row. A row whose `tableoid` names a relation outside the cursor's table and its descendants is no longer updated, deleted or refreshed; the operation fails. With `UseDeclareFetch=1`, SQLBulkOperations by bookmark acts on the bookmarked row. Before, it could act on a neighbouring row after an earlier update through the cursor.
- A converted statement may be at most 1 GB, the largest query the server accepts. ODBC escapes nested inside each other, such as `{fn insert(...)}`, can double the text at each level; such a statement now fails instead of allocating without bound.
- The driver names its server-side objects (prepared statements, cursors, keyset queries and its savepoint) from a counter kept per connection. Before, the names contained memory addresses of the driver. Names such as `_PLAN0x...` and `SQL_CUR0x...` seen in `pg_prepared_statements`, `pg_cursors` or the server log change form, and the driver's savepoint always has the same name.
- When the server does not report `standard_conforming_strings`, as servers before 8.1 and some proxies do not, the driver doubles backslashes in parameter values it puts into the statement text. Before, it left them as they were, and a server that reads backslash escapes could end the literal early.
- SQLGetData with `SQL_C_BINARY` on an `int4`, `uuid` or `int2vector` column returns `SQL_NO_DATA` once the value has been read, as for other columns. Before, every further call returned the value again.
- SQLColAttribute with `SQL_DESC_TYPE_NAME` or `SQL_DESC_LOCAL_TYPE_NAME` returns `interval` for a column of plain `interval` type. Before, it returned `SQL_SUCCESS` with length 0 and left the buffer as it was.
- In `SELECT @@IDENTITY` rewriting, the character that follows `@@identity` is kept. Before, `select @@identity;select ...` lost its `;` and `select @@identity from t` lost the blank.
- A column-wise parameter array bound with `SQL_C_DEFAULT` sends each row's value. Before, the driver stepped through the array by `BufferLength`, which ODBC ignores for fixed-length types, so it sent the first row's value for every row or read past the array.
- After a parameter-array execution is given up part-way, for example by SQLCancel or a rejected SQLPutData during data at execution, the next execution on the statement no longer sends the abandoned batch's rows ahead of its own statement.
- When SQLPutData or SQLParamData fails, or SQLCancel is called, during a SQLSetPos or SQLBulkOperations data-at-execution sequence, the pending operation is cancelled and autocommit is restored. SQLPutData accepts a zero-length piece after the first one, as ODBC allows; it was rejected with "bad cbValue".
- SQLCancel sends the server a cancel request only while the statement, or the inner statement the driver executes on its behalf, is executing a query. Before, it read the inner statement without the statement lock, while another thread could be freeing it.
- On Windows, a `SQL_C_CHAR` parameter that is not valid in the application's ANSI code page fails with `HY000` "Could not convert the current data ... to wide chars", as on other platforms. Before, it was sent as an empty string with a `01S01` warning.
- A character or binary parameter whose length indicator is negative and is not `SQL_NTS`, `SQL_NULL_DATA`, `SQL_DEFAULT_PARAM` or a data-at-execution value, such as `SQL_NO_TOTAL`, is refused with an error instead of being read as a huge length.
- SQLGetInfo, SQLGetConnectAttr, SQLDriverConnect and SQLColAttributeW return `HY090` for a negative buffer length, and SQLDriverConnect returns `HY009` for a NULL input connection string. Lengths that SQLDescribeCol, SQLColAttribute and their Unicode forms report are capped at 32767 instead of wrapping negative, and when a Unicode function cannot convert a string it returns an empty string with length 0.
- SQLGetDescField on an IRD writes the fields that ODBC defines as `SQLSMALLINT`, such as `SQL_DESC_TYPE`, `SQL_DESC_NULLABLE` and `SQL_DESC_PRECISION`, as 2 bytes. Before, it wrote 4 bytes, past the end of a correctly sized variable. An application that reads such a field into a 4-byte variable must now initialise it first. No field is written when the field identifier is invalid.
- SQLGetDescRec returns an empty name for a record of an ARD or APD, and returns the name's length whenever it succeeds, including when the name is truncated. SQLSetDescField with `SQL_DESC_NAME` on an IPD copies at most `BufferLength` bytes of a name that is not null-terminated.
- SQLSetStmtAttr refuses an IRD, an IPD or another statement's implicit descriptor as `SQL_ATTR_APP_ROW_DESC` or `SQL_ATTR_APP_PARAM_DESC`. SQLCopyDesc gives the target descriptor the type of the source, and refuses to copy an IRD or IPD into a descriptor that a statement uses as its ARD or APD.
- A `CX` connection attribute without a valid flag word, such as `CX=` or `CX=1c`, or with non-hex flag digits, leaves the options as they were. Before, an empty or short value set about twenty options from uninitialised memory, and non-hex digits turned every flag off.
- Every libpq keyword given in `pqopt` is passed to libpq. Before, the driver kept room for 30 keywords in all, its own included, and dropped the rest without an error, so a long `pqopt` could lose settings such as `target_session_attrs`, `gssencmode` or `require_auth`. A connection that relied on such a keyword being ignored now gets it applied.
- On Linux and other non-Windows platforms, connecting no longer changes the process locale. The driver used to call `setlocale(LC_CTYPE, "")` on every connect, replacing the application's `LC_CTYPE`. It now takes the client encoding of the ANSI driver from the application's current locale and, if that names no code set (the `C` locale of an application that never set one), from `LC_ALL`, `LC_CTYPE` or `LANG`. An application that sets a locale other than the one in its environment now gets the encoding of the locale it set.
- On unixODBC builds, a failed SQLExtendedFetch sets the row count to 0. Before, the row count was left holding a stale or meaningless value.
- The debug logs (MyLog and CommLog) no longer show passwords or other secrets in any form the connection string or `pqopt` syntax allows: braced, quoted, escaped, with blanks around `=`, under keywords such as `Passwd` or `sslpassword`, or under libpq's `oauth_client_secret` and other options libpq marks as secret. The value of a keyword the driver does not recognise is no longer logged, only its name. A masked secret is shown as `xxxxx` whatever its length; before, it was replaced one character at a time, so the log showed how long it was. The strings that the Unicode conversion routines handle are logged by length only.
- SQLSetConnectAttr(`SQL_ATTR_ENLIST_IN_DTC`) on a connection with an open local transaction fails with an error when the driver cannot roll that transaction back. Before, the failure was ignored and the enlistment went ahead; switching the connection to the distributed transaction then committed whatever was still open, and could not report it when that commit failed too.
- ConfigDSN and SQLConfigDataSource skip an attribute whose keyword is 33 bytes or longer, or whose value is `MAXPGPATH` bytes or longer, and apply the attributes after it. Before, such a value could be applied to the previous keyword or read past its buffer.
- On 64-bit platforms SQLGetDescField writes a whole `SQLLEN` (8 bytes) for `SQL_DESC_OCTET_LENGTH` on every descriptor type, and for `SQL_DESC_LENGTH` and `SQL_DESC_DISPLAY_SIZE` on an IRD, as ODBC defines these fields. The driver used to write only 4 bytes, so the rest of the application's variable kept whatever it held and a length could read back as huge or negative. An application that passes a 4-byte `SQLINTEGER` for these fields must pass a `SQLLEN`. SQLGetDescRec, whose `Length` argument was always a `SQLLEN`, now fills all of it.
- SQLGetDiagRec and SQLGetDiagField on a statement or connection handle now take that handle's lock, as the other entry points do, so they wait while another thread is in a call on the same handle instead of reading its errors as they change. On POSIX the statement lock is now recursive, like the connection lock. SQLCancel still takes no lock.
- SQLGetDiagRecW and SQLGetDiagFieldW no longer lose a piece of a long error message when the piece is cut inside a multibyte UTF-8 character. The partial character at either end of the piece is dropped instead, so a character that straddles two pieces is missing from both, where before the whole piece came back empty (SQLGetDiagFieldW) or as `Error: SqlState=...` (SQLGetDiagRecW).
- SQLGetDescField, SQLSetDescField, SQLGetDescRec, SQLSetDescRec, SQLCopyDesc and SQLFreeHandle(SQL_HANDLE_DESC) on a statement's implicit descriptors (the ARD, APD, IRD and IPD returned by SQLGetStmtAttr) now take that statement's lock, so they wait while another thread is in a call on the statement; SQLCopyDesc between two statements' descriptors takes both locks. Explicit descriptors from SQLAllocHandle(SQL_HANDLE_DESC) are not locked: an application must not change one while a statement it is attached to is in a call on another thread.
- On Windows, the driver creates its log files, and pgxalib its MSDTC log, readable and writable only by their owner, SYSTEM and Administrators. An existing log file is used only if it is owned by the current user, or by the owner the current user gives the files it creates, which for an elevated process is the Administrators group; its permissions are then reset that way. A log file that is a folder or a reparse point is refused. On every platform, a log file with more than one hard link is refused, and on POSIX a FIFO at the log path no longer blocks the application.
- `pgenlist.dll`, which MSDTC enlistment uses, is loaded only from the driver's folder. Before, it was searched for by name in the application's folder, the current folder and `PATH`. When it can't be loaded from the driver's folder, setting `SQL_ATTR_ENLIST_IN_DTC` fails with `HYC00`.

Fixes:

- SQLNumResultCols, SQLDescribeCol and SQLColAttribute on a prepared statement that the server cannot describe, such as one that names a table that does not exist, no longer lose memory on every call after the first. Each such call lost the copy of the statement that the call before it made ([#243](https://github.com/postgresql-interfaces/psqlodbc/issues/243)).
- SQLDriverConnect reports a completed connection string that does not fit the output buffer again: it returns `SQL_SUCCESS_WITH_INFO` with `01004`, sets the length argument to the length of the whole string, and copies the string up to the last keyword that fits. Since 17.00.0005 it returned `SQL_SUCCESS`, a length of 0 and an empty string, so the caller could not tell the string was cut short ([#229](https://github.com/postgresql-interfaces/psqlodbc/issues/229)).

## 18.00.0007

This release fixes the following vulnerabilities. All releases before 18.00.0007 are affected unless an entry gives a narrower range.

- Driver sends application memory to the server or returns it to the caller (CVE-2026-136499, [GHSA-2mrr-c82q-wc22](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-2mrr-c82q-wc22), CVSS 3.1 5.9 Medium)
- SQL injection with BIG5 aliases and the JOHAB, EUC_TW, EUC_CN and EUC_KR client encodings (CVE-2026-136500, [GHSA-2rjm-67gc-54r4](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-2rjm-67gc-54r4), CVSS 3.1 8.1 High)
- Positioned writes go to another user's table through name and case matching (CVE-2026-136501, [GHSA-38cc-jj5v-wrg6](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-38cc-jj5v-wrg6), CVSS 3.1 7.1 High)
- SQL injection and redirected writes because the driver reads SQL text differently from the server (CVE-2026-136502, [GHSA-4392-6j85-5q2q](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-4392-6j85-5q2q), CVSS 3.1 8.1 High)
- Use after free, double free and out-of-bounds writes in result and transaction clean-up (CVE-2026-136503, [GHSA-48v4-hjc5-hx8w](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-48v4-hjc5-hx8w), CVSS 3.1 7.5 High)
- Debug log records the database password in clear text (CVE-2026-136504, [GHSA-4cgj-r3wg-3rj2](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-4cgj-r3wg-3rj2), CVSS 3.1 5.0 Medium)
- Unchecked sizes and counters overflow driver buffers (CVE-2026-136505, [GHSA-4g4f-phc4-3qh7](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-4g4f-phc4-3qh7), CVSS 3.1 7.5 High)
- SQL injection through names the driver puts into its own queries (CVE-2026-136506, [GHSA-63r4-gjcj-f69v](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-63r4-gjcj-f69v), CVSS 3.1 7.5 High)
- Connection string injection in SQLDriverConnect and the MSDTC XA open string (CVE-2026-136507, [GHSA-7638-f7xp-wv22](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-7638-f7xp-wv22), CVSS 3.1 8.1 High)
- MSDTC connections drop the connection's TLS and channel binding settings (CVE-2026-136508, [GHSA-8q3q-86gx-g68g](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-8q3q-86gx-g68g), CVSS 3.1 6.8 Medium)
- Driver does not check that server replies match the queries it sent (CVE-2026-136509, [GHSA-98mx-57hv-xjpr](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-98mx-57hv-xjpr), CVSS 3.1 7.5 High)
- Statement after an abandoned parameter array sends the abandoned batch's rows instead of its own. Affects 12.02.0000 through 18.00.0006 (CVE-2026-136510, [GHSA-9j2v-p4pj-f4wj](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-9j2v-p4pj-f4wj), CVSS 3.1 4.8 Medium)
- An SSLmode value written with capitals or braces connects without TLS (CVE-2026-136511, [GHSA-9vpf-qm3q-xh5x](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-9vpf-qm3q-xh5x), CVSS 3.1 6.8 Medium)
- Buffer overflows when a converted value does not fit the application's buffer (CVE-2026-136512, [GHSA-c66p-8p63-p7mr](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-c66p-8p63-p7mr), CVSS 3.1 7.5 High)
- Another local user can redirect log files (incomplete fix for CVE-2026-120066) (CVE-2026-136513, [GHSA-g5jq-mpgp-mq7q](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-g5jq-mpgp-mq7q), CVSS 3.1 3.6 Low)
- Another database user can crash applications by changing a table they own (CVE-2026-136514, [GHSA-hcmw-j9px-6v23](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-hcmw-j9px-6v23), CVSS 3.1 6.5 Medium)
- Memory corruption and crashes when the driver rewrites statements for cursors and escapes (CVE-2026-136515, [GHSA-pw7w-x92p-r3q2](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-pw7w-x92p-r3q2), CVSS 3.1 7.5 High)

Behavior changes:

- With `SQL_ATTR_METADATA_ID` set to `SQL_TRUE`, or with the `LowerCaseIdentifier` setting on, the catalog functions (SQLColumns, SQLTables, SQLPrimaryKeys, SQLForeignKeys, SQLStatistics, SQLSpecialColumns, SQLColumnPrivileges, SQLTablePrivileges, SQLProcedures and SQLProcedureColumns) fold an unquoted name to lower case before they search, as the server does. They no longer search for the name as written first. An application that found a mixed-case table such as `"Users"` this way, by passing `Users`, now gets an empty result. To find such a table with `SQL_ATTR_METADATA_ID` set to `SQL_TRUE`, pass its name in double quotes, `"Users"`: the driver then searches for the name between the quotes as written, as ODBC defines for identifier arguments. A doubled quote between them stands for one quote, and blanks around the quotes are ignored. With only `LowerCaseIdentifier` on, quotes are not read that way; pass the exact name with that setting off. The Unicode forms of these functions (SQLColumnsW and the others) already folded the name first, and do not change.
- In a database whose encoding is single-byte, such as LATIN1 or SQL_ASCII, the server folds the accented letters of an unquoted name by its own locale, and the driver can't do the same. So when an unquoted name contains a non-ASCII letter, the driver no longer decides which table or column the name refers to. For such a name, `SELECT @@IDENTITY` returns NULL, and `Parse=1` takes the column descriptions from the server. The catalog functions return an empty result for such a schema, table, column or procedure name when `SQL_ATTR_METADATA_ID` or `LowerCaseIdentifier` is on; a catalog name, which they do not search for, has no effect on the result. A name in double quotes with `SQL_ATTR_METADATA_ID` on is not folded, so it is still found. When both are off, the catalog functions no longer retry an all upper case name such as `ÉTAT` in lower case.
- A braced connection-string value in which a multibyte lead byte precedes `}` is refused with `Connection string parse error`. An application that escapes such a value by doubling every `}` byte writes the same characters differently from one that escapes by character, and the driver can't tell which of the two wrote the value, so either reading of it can end the value early and have the rest parsed as further keywords. This applies to the ANSI entry points in the GBK, GB18030, Big5, SJIS, UHC, EUC_JP, EUC_KR and EUC_CN client encodings. A value without braces is unaffected.
- A fetch of a column bound as `SQL_C_DEFAULT` fails with `07006` when the column's type at fetch time is not the one `SQLDescribeCol` or `SQLColAttribute` reported, because the application sized its buffer for the reported type. This happens when another session alters the table between the describe and the execute, or when the server reports another type. A column that was never described is not checked, and `BufferLength` is ignored for the fixed-length C types again, as ODBC defines.
- When the MSDTC connection fails to log in, the driver no longer retries as the superuser `postgres` with the password `postgres`. It connects only with the credentials in the open string, which come from the application's connection. If those credentials can't finish the application's prepared transactions during MSDTC recovery, the transactions stay prepared on the server until an administrator commits or rolls them back. The connection's user and password must stay valid for as long as MSDTC may need to recover its transactions.
- A catalog function called without a schema name (SQLTables, SQLColumns, SQLSpecialColumns, SQLStatistics, SQLProcedures and SQLProcedureColumns) now has the server compare the schema against `current_schema()`, instead of the driver putting the schema name it had cached into the query. In a session whose `search_path` names no existing schema, `current_schema()` is NULL and the comparison matches no row, so such a call fails with `07009` "The specified table does not exist" where it used to answer for a table of that name in another schema, a temporary table of another session included. The driver's cached name could also be out of date after a change of `search_path` it did not see.
- When the driver parses a statement itself (with `Parse=1`, or for an updatable cursor) or rewrites `SELECT @@IDENTITY`, it sends one more query to the server for each table name that has no schema, to ask which schema the name refers to. Before, it used the result of `current_schema()` that it had cached. That could be out of date after a change of `search_path`, and it did not cover temporary tables, so a positioned update or delete could go to a table of the same name in another schema. A table name written with its schema, such as `public.orders`, does not send the query.
- In autocommit mode, a statement that needs a cursor also runs in a transaction of the driver's own. When such a statement fails and leaves that transaction aborted, the driver now ends it. Before, with `Protocol=7.4-0`, which turns the driver's rollback on error off, every later statement on the connection failed with `25P02`, and the application could not clear it: SQLEndTran is a no-op while the connection is in autocommit and has no transaction of the application's own. With `Protocol=7.4-1` or `7.4-2` the driver had already undone the error through its savepoint, so the behaviour there is unchanged.
- A statement whose result the driver refuses no longer leaves its cursor open on the server. This covers a keyset (ctid/oid) column that does not fit, a column count or a column type that changed between fetches, and a reply with fewer columns than the cursor has key fields. Before, the cursor stayed declared until the transaction ended, and the next statement on the same handle was refused with `42P03` and the name of that cursor. With `Protocol=7.4-1` or `7.4-2` the rollback to the driver's savepoint discarded the cursor, so this showed only with `Protocol=7.4-0`.
- In the SJIS, BIG5, GBK, UHC, GB18030, EUC_JP, EUC_JIS_2004, EUC_CN, EUC_KR, EUC_TW and JOHAB client encodings, the driver takes a byte as the second byte of a character only if it is in that encoding's range for one. A quote or other ASCII byte after a lead byte is now treated as itself, so a quote is doubled in a literal. The server rejects such input in any case. The lead byte ranges of SJIS, BIG5 and GB18030 now match the server's.
- SQLSetPos with `SQL_UPDATE` and SQLBulkOperations fail with `HY000` "the bound buffer holds only part of the column value" for a column whose length/indicator buffer is larger than its bound buffer, which is the case after a fetch truncated the value. Before, the driver read past the bound buffer and sent what it found there. To write the other columns of such a row, set the column's length/indicator to `SQL_COLUMN_IGNORE`.
- These Unicode functions terminate the string they return in the application's buffer when it is as long as the buffer or longer: SQLDescribeColW, SQLColAttributeW, SQLGetCursorNameW, SQLNativeSqlW, SQLGetInfoW, SQLGetConnectAttrW, SQLGetDescFieldW, SQLGetDescRecW, SQLGetDiagFieldW, and SQLDriverConnectW and SQLBrowseConnectW for the output connection string. Before, such a string was copied without a terminator. Such a string now loses its last character to the terminator, and the function returns `SQL_SUCCESS_WITH_INFO` with the whole length. SQLDescribeColW, SQLGetCursorNameW and SQLNativeSqlW returned `SQL_SUCCESS` for a string exactly as long as the buffer, and the functions that take the length in bytes did so for some odd lengths.
- When the driver substitutes the parameters itself (`UseServerSidePrepare=0`, or a statement handle that has run a parameter array), describing a prepared statement before SQLExecute, with SQLNumResultCols, SQLDescribeCol or SQLColAttribute, sends `NULL` cast to the type of the literal SQLExecute writes for each parameter's bound SQL type, such as `NULL::int4`, instead of the current contents of the bound buffers. ODBC lets the application fill those buffers as late as SQLExecute, so they need not hold a value yet, and the described column types are the executed ones, which the `07006` check above compares against. A statement whose result type depends on a parameter written directly after a type name, such as `select date ?` or `select interval ?`, now fails to describe before execute with `42703`, as it already did with server-side prepare; SQLExecute is unaffected.

## 18.00.0006

This release fixes the following vulnerabilities. All releases before 18.00.0006 are affected unless an entry gives a narrower range.

- Large-object read overflows the application buffer (CVE-2026-120057, [GHSA-qhmr-5339-q33r](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-qhmr-5339-q33r), CVSS 3.1 7.5 High)
- Row cache overflow when a later FETCH changes the column count (CVE-2026-120058, [GHSA-6rmx-9q62-4w6m](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-6rmx-9q62-4w6m), CVSS 3.1 7.5 High)
- Driver uses a server-supplied column name as a format string (CVE-2026-120059, [GHSA-44rq-72jh-x2h8](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-44rq-72jh-x2h8), CVSS 3.1 6.8 Medium)
- Driver does not validate server-supplied counts and lengths (CVE-2026-120060, [GHSA-4mfx-cfxx-c877](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-4mfx-cfxx-c877), CVSS 3.1 5.9 Medium)
- ODBC escape parser stack buffer overflow (CVE-2026-120061, [GHSA-hfm6-qfx8-v4xq](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-hfm6-qfx8-v4xq), CVSS 3.1 7.5 High)
- SQL injection through SQLSpecialColumns table and schema names. Affects 17.00.0006 through 18.00.0005 (CVE-2026-120062, [GHSA-gg8f-fx3w-rj33](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-gg8f-fx3w-rj33), CVSS 3.1 7.5 High)
- Stack buffer overflow when quoting long schema and table names (CVE-2026-120063, [GHSA-285r-84w3-xcxv](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-285r-84w3-xcxv), CVSS 3.1 5.9 Medium)
- Driver does not validate column numbers and row indexes in binding and descriptor functions (CVE-2026-120064, [GHSA-7pq2-q7mj-ph8c](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-7pq2-q7mj-ph8c), CVSS 3.1 7.5 High)
- Driver does not escape a server-supplied column name in its updatable-cursor queries (CVE-2026-120065, [GHSA-9cg8-r57h-h6jj](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-9cg8-r57h-h6jj), CVSS 3.1 7.1 High)
- Log files are created with default permissions at a predictable path and follow symbolic links (CVE-2026-120066, [GHSA-wj7r-6pj3-62g8](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-wj7r-6pj3-62g8), CVSS 3.1 5.3 Medium)
- Stack buffer overflow when reading the keyset (ctid/oid) columns of an updatable cursor (CVE-2026-120067, [GHSA-3r96-h2q4-6pxh](https://github.com/postgresql-interfaces/psqlodbc/security/advisories/GHSA-3r96-h2q4-6pxh), CVSS 3.1 5.9 Medium)

The release also contains these hardening changes. They have no demonstrated attack path and no CVE.

- SQLSetDescRecW stored a freed buffer and the address of a local variable as deferred bound data. ODBC defines no Unicode form of SQLSetDescRec, and driver managers call only SQLSetDescRec, so only an application that calls the driver's SQLSetDescRecW export directly reaches it. It now stores the application's pointers, as SQLSetDescRec does.
- SQLColumns returned uninitialized relkind and table OID values when the table query returned no rows.
- convert_linefeeds could dereference a NULL pointer in one build configuration.
- secure_sscanf limits an over-wide %Ns width, msgtowstr checks for a zero buffer length, and the MSDTC connect-string append is bounded.

## 18.00.0005

- Fix heap memory corruption when an application binds more than 32767 parameters on one statement: SQLBindParameter now rejects parameter numbers outside 1..32767 with SQLSTATE 07009 (GHSA-cmfx-rm3r-p2jr)
- Fix the placeholder cast being truncated from parameter 1000 on, which failed with type "timestam" does not exist (#221)
- Report the largest column size instead of SQL_NO_TOTAL (-4) as COLUMN_SIZE for bytea in SQLGetTypeInfo, which broke bytea parameters through MSDASQL (#215, #218)
- Build Windows OpenSSL 3.5.9 in CI (#219)

## 18.00.0004

- Fix the result-conversions regression test on big-endian systems (#213)

## 18.00.0003

- Report SQLSTATE 22003 for out-of-range integer conversions instead of silently returning the wrapped low bits (#207, #210, #211)
- Fix statement-level rollback (Protocol=7.4-2) discarding the whole transaction on a syntax error (#203, #204)
- Don't wrap internal queries in a savepoint at rollback-on-error level 0 (Protocol=7.4-0), which lost transactions on servers without SAVEPOINT support (#208, #209)
- Redact the database password (ODBC PWD and libpq pqopt password) in debug logs (#206)
- Fix hang on COPY ... FROM STDIN / TO STDOUT: report it as unsupported and keep the connection usable (#202)
- Fix 'infinity'/'-infinity' dates silently returned as today's date (#199)
- Document connection string escaping rules (#140, #197)
- Resolve Visual Studio 2026 (v18) build issues and circular dependencies (#201)
- Add Windows on Arm (ARM64) CI build and regression testing (#196)
- Build Windows OpenSSL 3.5.8 in CI (#205)

## 18.00.0002

- Use signed type for error status (#193)
- Redact sensitive connection parameters in driver logs
- Fix double-free / heap corruption during SQLDisconnect cleanup (#189, #190)
- Clear PGresults from per-query rollback (#188)
- Validate UTF-16 surrogate pairs before combining (#187)
- Pass SQLSetDescRec field values correctly (#186)
- Avoid reading before leading string literals (#185)
- Detach freed app descriptors from statements (#183)
- Reject invalid SQLPutData lengths (#182)
- Reject overlong cursor names (#178)
- Fix version reporting (#181)
- Handle ARD bookmark allocation failure (#179)
- Validate percent escapes before decoding (#175)
- Avoid reading past conn_settings end (#176)
- Fix stack buffer overflow in getPrecisionPart() (#173, #174)
- Fix SQLPrimaryKeys to exclude INCLUDE columns from results (#171)
- Use openssl 3.5.5 (#169)

## 18.00.0001

- No code changes from 18.00.0000

## 17.00.0010

- No code changes from 17.00.0009

## 18.00.0000

- No changes from 17.00.0009

## 17.00.0009

- Enhancement: Fix tests for PostgreSQL version 19 (standard_conforming_strings always on) [PR #162](https://github.com/postgresql/psqlodbc/pull/162) Author: [Dave Cramer](https://github.com/davecramer)
- CI: Upgrade GitHub Actions workflow - use prebuilt PostgreSQL binaries, parallel matrix builds, separate release job [PR #157](https://github.com/postgresql/psqlodbc/pull/157) Author: [F.D.Castel](https://github.com/fdcastel)

## 17.00.0008

- Security: Update OpenSSL to version 3.3.6 (CVE-2025-15467) [issue #158](https://github.com/postgresql/psqlodbc/issues/158) Author: [Dave Cramer](https://github.com/davecramer)
- Fix: Fixes for issue #153 [PR #155](https://github.com/postgresql/psqlodbc/pull/155) Author: [F.D.Castel](https://github.com/fdcastel)
- Fix: Bug causing out-of-bounds memory access in AddUpdated when updating cached row status [PR #151](https://github.com/postgresql/psqlodbc/pull/151) Author: [Yashwanth Chandolu](https://github.com/yashwanthchandolu)
- Fix: Check for errors in convert_to_pgbinary instead of ignoring return value of -1 from pg_bin2hex [PR #150](https://github.com/postgresql/psqlodbc/pull/150) Author: [Dave Cramer](https://github.com/davecramer)

## 17.00.0007

- Fix: GetDescRec on big-endian architectures [PR #130](https://github.com/postgresql/psqlodbc/pull/130) Author: [Christoph Berg](https://github.com/df7cb)
- Refactor: use operator(pg_catalog.operator) to fully qualify the operator [PR #139](https://github.com/postgresql/psqlodbc/pull/139) Author: [Dave Cramer](https://github.com/davecramer)
- Fix: Make sure the null terminator len_for_wcs_term is included in the decision to realloc [PR #145](https://github.com/postgresql/psqlodbc/pull/144) Author: [Mark Maker](https://github.com/markmaker)
- Refactor: check the datestyle before setting it, if it is different than ISO change it, otherwise leave it as is [PR #144](https://github.com/postgresql/psqlodbc/pull/144) Author: [Dave Cramer](https://github.com/davecramer)

## 17.00.0006

- Refactor: Comprehensive variable naming improvements across the codebase [PR #125](https://github.com/postgresql/psqlodbc/pull/125) Author: [Dave Cramer](https://github.com/davecramer)
- Enhancement: Renamed ConnectionClass structure variables for better readability (e.g., pqconn → postgresConnection, status → connectionStatus) Author: [Dave Cramer](https://github.com/davecramer)
- Enhancement: Improved StatementClass structure variable names for clarity (e.g., hdbc → connectionHandle, curres → currentResult) Author: [Dave Cramer](https://github.com/davecramer)
- Enhancement: Updated QResultClass structure variables with more descriptive names (e.g., rstatus → resultStatus, num_fields → columnCount) Author: [Dave Cramer](https://github.com/davecramer)
- Documentation: Updated inline comments to reflect new variable naming conventions Author: [Dave Cramer](https://github.com/davecramer)
- Maintenance: Removed unnecessary prefixes from variable names (e.g., __error_message → errorMessage) Author: [Dave Cramer](https://github.com/davecramer)
- Enhancement: Replaced abbreviations with full words for better code readability Author: [Dave Cramer](https://github.com/davecramer)
- Maintenance: Updated all references to renamed variables throughout the codebase Author: [Dave Cramer](https://github.com/davecramer)
- Documentation: Added comprehensive variable mapping documentation for future reference Author: [Dave Cramer](https://github.com/davecramer)

## 17.00.0005

- Security: fix possible int overflow [PR #121](https://github.com/postgresql/psqlodbc/pull/121) fixes [issue #119](https://github.com/postgresql/psqlodbc/issues/119) Author: [Dave Cramer](https://github.com/davecramer)
- Fix: Use memset if memset_s is not available [PR #107](https://github.com/postgresql/psqlodbc/pull/107) Author: [Favian (Ian) Samatha](https://github.com/faviansamatha)
- Feature: Safe sscanf implementation [PR #108](https://github.com/postgresql/psqlodbc/pull/108) Author: [Colin](https://github.com/colin)
- Fix: Don't assume output connection string has size MAX_CONNECT_STRING [PR #106](https://github.com/postgresql/psqlodbc/pull/106) Author: [Micah Baker](https://github.com/micahbaker)
- Security: Change memset to memset_s/SecureZeroMemory [PR #105](https://github.com/postgresql/psqlodbc/pull/105) Author: [Favian (Ian) Samatha](https://github.com/faviansamatha)
- Security: Replace unsafe string-to-number conversions [PR #103](https://github.com/postgresql/psqlodbc/pull/103) Author: [Favian (Ian) Samatha](https://github.com/faviansamatha)
- Build: Update main.yml to use wix version 6.0.0 [PR #104](https://github.com/postgresql/psqlodbc/pull/104) Author: [Dave Cramer](https://github.com/davecramer)
- Fix: Fix possible use of uninitialized memory (Issue #99) [PR #100](https://github.com/postgresql/psqlodbc/pull/100) Author: [Dave Cramer](https://github.com/davecramer)
- Fix: Change SpecialColumns to return correct information for unique indexes [PR #97](https://github.com/postgresql/psqlodbc/pull/97) Author: [Dave Cramer](https://github.com/davecramer)
- UI: Update the font and layouts of all dialogs to improve their look and feel [PR #91](https://github.com/postgresql/psqlodbc/pull/91) Author: [Keith Wedinger](https://github.com/keithw)
- Security: Update OPENSSL to 3.3.3 Author: [Dave Cramer](https://github.com/davecramer)
- Test: Test with just unique keys [PR #87](https://github.com/postgresql/psqlodbc/pull/87) Author: [Dave Cramer](https://github.com/davecramer)
- Fix: Fix duplicate component codes [PR #75](https://github.com/postgresql/psqlodbc/pull/75) Author: [Christian Ullrich](https://github.com/christianu)
- Documentation: Add new test table for SQLSpecialColumns [PR #85](https://github.com/postgresql/psqlodbc/pull/85) Author: [Dave Cramer](https://github.com/davecramer)
- Fix: Fix spelling of 'statement_deferred' [PR #86](https://github.com/postgresql/psqlodbc/pull/86) Author: [Dave Cramer](https://github.com/davecramer)
- Documentation: Fix release notes to properly reflect changes [PR #81](https://github.com/postgresql/psqlodbc/pull/81) Author: [Dave Cramer](https://github.com/davecramer)

/

## 17.00.0004

- Fix: Install the drivers with short file names [PR #76](https://github.com/postgresql-interfaces/psqlodbc/pull/76) Author: [Christian Ullrich](https://github.com/)

## 17.00.0003

- Chore: Remove the NMAKE build system for installers [PR #65](https://github.com/postgresql-interfaces/psqlodbc/pull/65) Author: [Christian Ullrich](https://github.com/)
- Use WiX 5 by @chrullrich [PR #66](https://github.com/postgresql-interfaces/psqlodbc/pull/66) Author: [Christian Ullrich](https://github.com/)
- Fix:fix small memory leak in 'CC_initial_log' function by @iobnc [PR #67](https://github.com/postgresql-interfaces/psqlodbc/pull/67) Author: [iobnc](https://github.com/iobnc)
- Fix typo failing the Rebuild target by @chrullrich [PR #68](https://github.com/postgresql-interfaces/psqlodbc/pull/68) Author: [Christian Ullrich](https://github.com/)
- Correct wrong string method calls by @chrullrich [PR #69](https://github.com/postgresql-interfaces/psqlodbc/pull/69) Author: [Christian Ullrich](https://github.com/)
- Fix PG_ErrorInfo and ER_ReturnError when error message is larger than 65535 bytes [PR #70](https://github.com/postgresql-interfaces/psqlodbc/pull/70) Author: [r33s3n6](https://github.com/r33s3n6)
- Release: Update version numbers [PR #77](https://github.com/postgresql-interfaces/psqlodbc/pull/77) Author: [Dave Cramer](https://github.com/davecramer)

Full Changelog: REL-17_00_0002...REL-17_00_0003 (https://github.com/postgresql-interfaces/psqlodbc/compare/REL-17_00_0002...REL-17_00_0003)

## 17.00.0002

- Fix: Fix MSI error messages by in [PR #58](https://github.com/postgresql-interfaces/psqlodbc/pull/58) Author: [Christian Ullrich](https://github.com/)
- Release: Update version numbers [PR #52](https://github.com/postgresql-interfaces/psqlodbc/pull/52) Author: [Dave Cramer](https://github.com/davecramer)

Full Changelog: REL-17_00_0001...REL-17_00_0002 (https://github.com/postgresql-interfaces/psqlodbc/compare/REL-17_00_0001...REL-17_00_0002)

## 17.00.0001

- Release: Use REL_17_STABLE by @davecramer in [PR #53](https://github.com/postgresql-interfaces/psqlodbc/pull/53) Author: [Dave Cramer](https://github.com/davecramer)
- fix:Another place where refcnt in the COL_INFO object is unfortunately erased. [PR #55](https://github.com/postgresql-interfaces/psqlodbc/pull/55) Author: [Alexandr Kuznetsov](https://github.com/progmachine)

Full Changelog: REL-17_00_0000...REL-17_00_0001 (https://github.com/postgresql-interfaces/psqlodbc/compare/REL-17_00_0000...REL-17_00_0001)

## 17.00.0000

- Release: Update version numbers [PR #52](https://github.com/postgresql-interfaces/psqlodbc/pull/52) Author: [Dave Cramer](https://github.com/davecramer)

Full Changelog: REL-17_00_0000...REL-16_00_0006 (https://github.com/postgresql-interfaces/psqlodbc/compare/REL-17_00_0000...REL-16_00_0006)

## 16.00.0006

- Change: Build against PostgreSQL 17 RC1 [PR #44](https://github.com/postgresql-interfaces/psqlodbc/pull/44) Author: [Dave Cramer](https://github.com/davecramer)
- Fix: Double free of COL_INFO object [PR #48](https://github.com/postgresql-interfaces/psqlodbc/pull/48) Fixes [Issue #47](https://github.com/postgresql-interfaces/psqlodbc/issues/47) Author: [Alexandr Kuznetsov](https://github.com/progmachine)

Full Changelog: REL-16_00_0006...REL-16_00_0005 (https://github.com/postgresql-interfaces/psqlodbc/compare/REL-16_00_0006...REL-16_00_0005)

## 16.00.0005

- Fix: if the connection is broken when calling SQLFreeHandle, the client can't be notified [PR #1](https://github.com/postgresql-interfaces/psqlodbc/pull/1) Author: [Adrian Grucza](https://github.com/apgrucza)
- Perf: Use mimalloc to improve performance and reduce memory allocation lock contention [PR#6](https://github.com/postgresql-interfaces/psqlodbc/pull/6)
- Add: Build and release using github actions [PR#7](https://github.com/postgresql-interfaces/psqlodbc/pull/7)
- Add: Support building against VC17 on AMD64 [PR#9](https://github.com/postgresql-interfaces/psqlodbc/pull/9) Author: [Adrian Grucza](https://github.com/apgrucza)
- Fix: Fixed typos in all source code and documentations [PR#11](https://github.com/postgresql-interfaces/psqlodbc/pull/11) Author [Hunaid Sohail](https://github.com/Hunaid2000)
- Fix: during call SQLFreeHandle, if the connection is broken the client is not notified PR #12 Author: [Adrian Grucza](https://github.com/apgrucza)
- Fix: Key caches based on software versions PR #13\< Author: [Adrian Grucza](https://github.com/apgrucza)
- Add: Add mimalloc release PR #14 Author: [Adrian Grucza](https://github.com/apgrucza)
- Fix: Use strdup on non-Windows systems PR #17 Author: [Adrian Grucza](https://github.com/apgrucza)
- Add: Implementation of SQLSetDescRec & SQLGetDescRec functions [PR#23](https://github.com/postgresql-interfaces/psqlodbc/pull/23) Author [Hunaid Sohail](https://github.com/Hunaid2000)
- Fix: Fix Memory leaks [Issue #8](https://github.com/postgresql-interfaces/psqlodbc/issues/8) [PR#25](https://github.com/postgresql-interfaces/psqlodbc/pull/25) Author: [Alexandr Kuznetsov](https://github.com/progmachine)
- Fix: SQLGetData function can return an incorrect SQLSTATE [Issue #33](https://github.com/postgresql-interfaces/psqlodbc/issues/33) [PR #35](https://github.com/postgresql-interfaces/psqlodbc/pull/35) Author: Carlos García
- Change: Build against PostgreSQL 17 Beta3 [PR #37](https://github.com/postgresql-interfaces/psqlodbc/pull/37) Author: [Dave Cramer](https://github.com/davecramer)

Full Changelog: REL-16_00_0005...REL-16_00_0000 (https://github.com/postgresql-interfaces/psqlodbc/compare/REL-16_00_0005...REL-16_00_0000)

## 16.00.0000

- Use autoconf to check for stdbool.h.
- Make it possible to use standard bool on Windows.

## 15.00.0000

- Fix a bug that SQLGetDiagField(SQL_DIAG_NUMBER) with SQL_HANDLE_DBC returns SQL_NO_DATA even if an error record exists.
- Fix a typo "RECISION" which should be "PRECISION".
- Enable SQLColumnPrivileges functionality.
- Currently SQLColumnPrivileges() call fails. Fix a typo which is the cause.
- Fix a bug that SQLColAttribute returns wrong column name.

## 13.02.0000

- Fix a bug of CC_send_query_append() when the ignore_roundtrip_time flag is onRemove a mylog() call which is a duplicate of the preceding MYLOG() macro call.

Also direct use of mylog() should be avoided because mylog() uses lots of CPU.

- Noticed that the password field on the PostgreSQL Connection

dialog is always focused when empty, even when other fields that appear earlier on the dialog (and in the tab order) are empty. This is only a minor annoyance, but it does seem like it would be contrary to the expectation of most users. I would propose separating the conditional to inform the user that the password is required, but still focus the first empty field.

- Remove REFCUR_SUPPORT, add FetchRefcursors setting
- Support fetching results from multiple refcursors

Multiple result sets are returned if multiple refcursors are found Works with both ODBC CALL and PostgreSQL CALL syntaxes Query must be executed in a transaction to avoid cursors being closed Now works when output parameters are present.

- Named parameter binding support
- Use ODBC 3 column names for the result set of catalog functions.

## 13.01.0000

- Fix a bug of CC_send_query_append() when the ignore_roundtrip_time flag is on.
- Add a call for SQLDescribeCol() before SQLExecute() to prepare-test.

The diff of the result was reported by Mangold Fabian and will be fixed in the later commit.

- Add a \*update returning\* test case to insertreturning regression test.

The diff of the result was reported by Patrick Cheung and will be fixed in the later commit.

- Let SQLDescribeCol() use parsed result when the current executed result is NULL.

This change fixes the diff of prepare-test regression test reported by Mangold Fabian.

- Let SQLExecute() destroy the old result first.

This change fixes the diff of insertreturning-test regression test reported by Patrick Cheung.

- Forget to apply disable_convert_func flag to VARCHAR and LONGVARCHAR.
- Prioritize DISABLE_KEEPALIVE checkbox over the disable_keepalive bit of ExtraOptions.
- Format check for ExtraOptions of setup dialog.

## 13.00.0000

- Add support for CONVERT scalar function.
- Cope with the case that openssl libraries link msvc runtimes other than libraries which psqlodbc or libpq links.
- Call AC_CHECK_SIZEOF() or AC_CHECK_TYPES() macros at earlier stage where LIBS variable isn't set yet.

These macros compile and run some programs. On some platforms(with some linker options like --no-as-needed in Lnux Gnu linker) the programs try to link libraries specified by LIBS variable at run time. There are some cases that the programs fail due to missing library which is actually not needed and AC_CHECK_SIZEOF() returns 0.

- Fix a compilation error with GCC 10 due to conflicting variable names.

Patch by Paul Wise.

- Remove curr_param_result property of StatementClass and separate parsed result from the exec result.
- Add support for development with VC16(Visual Studio 2019).

MSToolsVersion parameter of BuildAll.ps1 and of regress.ps1 are deprecated.

- Hold the first and last result for parametrized SQL statements with array of parameters.

This would improve the performance of bulk inserts/updates etc.

- Revise the handling of QResultClass list.

Introduce macros QR_concat(), QR_detach() and QR_next().

- Correct the handling of SQL_ROW_ERROR and SQL_ROW_SUCCESS_WITH_INFO.
- Remove the single table restriction in SC_set_SS_columnkey.
- Improve error reporting about SC_pos_reload_needed().

## 12.02.0000

- Add a new \*Display Optional Error Message\* option.

This option allows to display error messages other than primary one. Also add documentation about the option and \*Numeric as\* option.

- Handle notice messages in libpq_bind_and_exec().

Sets and resets a notify receiver around PQexecParams() or PQexecPrepared().

- Ignore PQtransactionStatus PQTRANS_ACTIVE in LIBPQ_update_transaction_status(). PQTRANS_ACTIVE isn't a transaction status.
- Improve execution of parameterized SQL statements with arrays of parameters by sending chunks of SQL statements.

If SQL_ATTR_CURSOR_TYPE of an statement is SQL_CURSOR_FORWARD_ONLY, SQL_ATTR_CONCURRENCY is SQL_CONCUR_READ_ONLY and extended protocol isn't used, the batch execution of the statement is possible. A new option Batch Size was introduced for such cases.
Batch Size: Split an array (of parameters) into chunks of Batch Size to execute statements. The last chunk may contain less than Batch Size elements. Setting 1 to this option forces the current one by one execution.
Also turn off use_server_side_prepare option temporarily when batch execution is possible.

- Change SC_execute() so that it returns a return code which is not affetced by the preceding results. It's necessary for batch execution with arrays of parameters.
- Add a new option IgnoreTimeout.

Some tools issue issue SQLSetStmtAttr(.., SQL_ATTR_QUERY_TIMEOUT,,) internally and sometimes it's difficult for users to change the timeout value. You can disable the timeout by turning on this option.

- An improvement for psqlodbc developers.

Make it possible to call some shell scripts from other directories.

## 12.01.0000

- Fix result-conversions regression test.
- Remove tests for abstime type because the type was removed in PG12.
- Update results for PG12's new floating point output format.
- Fix the bug that causes Error : A parameter cannot be found that matches parameter name�ene'.
- Check BuildResult(the result of drivers build) before building installers.
- Enclose the command part \* Find_VSDir $vc_ver \* with parentheses so that the subsequent \* -ne "" \* isn't considered to be a parameter.
- Cope with the removal of pg_class.relhasoids in PG12 correctly when retrieving updatable cursors.

## 12.00.0000

- Fix the bug that SQLGetDescField() for Field SQL_DESC_COUNT returns SQLINTEGER value which should be of type SQLSMALLINT.
- SQLGetTypeInfo() filters SQL_TYPE_DATE, SQL_TYPE_TIME and SQL_TYPE_TIMESTAMP for ODBC 2.x applications.
- Added support for scalar functions TIMESTAMPADD(), TIMESTAMPDIFF() and EXTRACT() functions.
- The macro IS_NOT_SPACE() is used for not pointers but integers.
- Fix a crash bug when SQLProcedureColumns() handles satisfies_hash_partition().

The proargmodes column of satisfies_hash_partition()'s pg_proc entry is not null but the proallargtypes column is null.
Per report from James.wang.

## 11.01.0000

- Correct the rgbInfoValue returned by SQLGetInfo(SQL_TIMEDATE_FUNCTIONS, ..).

Pointed out by Song X. Gao.

- Because the field 'relhasoids' was dropped in PG12, psqlodbc drivers would have some troubles with PG12 servers.

Report and patch by Vladimir Kokovic.

- Register drivers {PostgreSQL ANSI} and {PostgreSQL Unicode} during installation on 64bit Windows so that users could use the same connection strings in both x86 and x64 environments.

Per report from Grant Shirreffs.

- Correct the rgbInfoValue returned by SQLGetInfo(SQL_LIKE_ESCAPE_CLAUSE, ..).

Pointed out by Grant Shirreffs.

- Fix a typo in SQLForeignKeys-ResultSet-Column. 'deferrablity' should be 'DEFERRABILITY'.

Report from Alexander Roskamp.

- Correct the rgbInfoValue returned by SQLGetInfo(.., SQL_NUMERIC_FUNCTIONS(SQL_SYSTEM_FUNCTIONS or SQL_STRING_FUNCTIONS, ..).

Pointed out by Grant Shirreffs.

- Bug fix: don't forget to set parameter numbers while handling escaped ODBC functions.

Report and patch by Grant Shirreiffs.

- ix test_connection() in setup.c so that settings of conn_settings and pqopt option are reflected properly.

## 11.00.0000

- Remove obsolete maps pointed out.

POWER -\> pow, CONCAT -\> textcat, LEFT -\> ltrunc, RIGHT -\> rtrunc
Patch by Daniel Cory.

- Remove connSettings option and/or pqopt option from the OutConnectionString parameter of SQLDriverConnect() when each option doesn't exist in InConnectionString parameter.
- The parameters should be cast because parameters of concat() function are variadic "any".
- Unbuffered-IO in Windows is incredibly slow. Instead call fflush() after fprintf().
- Add an alias DX of \*Database\* keyword for connection strings to avoid the use of "database" keyword which has a special meaning in some apps or middlewares.
- numeric items without precision are unlimited and there's no natural map between SQL Data types.

Add an option \*Numeric(without precision) as\*.

- Fix a bug that SQLSpecialColumns() returns oid/xmin incorrectly when a table does not exist.

Patch by Quan Zongliang.

## 10.03.0000

- Put back the handling of lock_CC_for_rb variable. The variable lock_CC_for_rb should be held per connection.

Per report from Ayman Samamry.

- Fix SQLGetTypeInfo() so that it filters SQL_TYPE_DATE, SQL_TYPE_TIME or SQL_TYPE_TIMESTAMP for ODBC 2.x applications.

Per report from Oleg Tonkikh.

- Revise ConfigDSN() so that it handles the 4th parameter(lpszAttributes) correctly.

Per report from Haribabu Kommi.

- Fix a crash bug when handling error messages. Also modified some error messages.
- Let SQLTables() or SQLTablePrivileges() show partition tables.
- Fix build on Solaris defined(__SUNPRO_C) using Solaris Studio
- Reduce DB access to pg_class or pg_index by caching relhasoids, relhassubclass etc. It would improve the performance of SQLSetPos() or SQLBulkOperations() very much in some cases.

Per report from Takayuki Tsunakawa.

## 10.02.0000

- It's safer to call setlocale(LC_CTYPE, "") than calling setlocale(LC_ALL, "").

Report and patch by Mario De Frutos.

- Avoid replacing effective notice messages.

Report from Wolfgang Apolinarski.
Patch by Clemens Ladisch.

- Handle MALLOC/REALLOC errors while fetching tuples more effectively.

Per report from Haruka Takatsuka.

- Make SQLSetPos(SQL_DELETE/SQL_REFRESH) more effective. Because queries calling currtid(2) like select .. from .. where ctid=currtid2(.., ..) cause Seq Scan, their execution may be very slow. It is better to execute queries using subqueries like select .. from .. where ctid=(select currtid2(.., ..)) because they cause Tid Scan. Report and changes by Tsunakawa Takayuki.
- Fix a crash bug in AddDeleted().

Report and patch by Takayuki Tsunakawa.

## 10.01.0000

- Call Get-VSSetupInstance to detect Visual Studio installations whose version \>= 15 when VSSetup module is available.
- Review the handling of @@IDENTITY when a column's default is nextval(a_sequence) but the column isn't a serial. Unfortunately the function pg_get_serial_sequence() doesn't work for sequences which aren't serial type.
- Add add an option -NoPDB to buildInstallers.ps1.

The switch option can be specified so as to exclude PDB files from the installers.

- Fix a bug in pgdebug_realloc().
- Free any data at exec params before the statement is executed again or the next set of parameters is processed. If not, then there will be a memory leak when the next SQLParamData/SQLPutData is called.

Per report from Mihai Giurgeanu

- Review the level of MYLOG, QLOG.

Divide \*level 1(detail)\* log into \*level 1(tuple level)\* log and \*level 2(detail)\* log.

## 10.00.0000

- Fix multibyte handling of ansi driver.
- Handle PG 10 identity columns.
- For PG10 servers, we will never see "unknown" output columns.
- Improve @@identity handling.

Use multibyte-aware eatTableIdentifiers() instead of next_name_token().
Use identifierEscape() to escape single quotes or double quotes.

- PG_PRINTF_ATTRIBUTE instead of printf in __attribute__((format(printf, .., ..))) function attribute.
- Review the use of encoded_nextchar().

Remove variables which work in conjunction with encstr(encoded_str) so as to avoid misleadingness.

- Use pg_get_serial_sequence() to get serial sequence of identity columns or serial columns.

pg_get_serial_sequence() for identity columns became available in PG 10.

- Preparation for development with VC15(VS 2017).
- Fix the bug that 'create table T_$001 (\\81c)' fails when useServerSidePrepare is turned on.

Per report from Gregory Pruss.

## 09.06.0500

- Fix a segfault on ResolveOneParam() function while executing a query after calling SQLSetStmtAttr(.., SQL_ATTR_APP_PARAM_DESC, an_ARD_for_another_statement, ..).
- Fix a linkage error when doing installcheck for test/win.mak.

Report and patch by Kazuki Uehara.

- Fix a bug when fetching bytea field to SQL_C_BINALY data. It's bad to double count of bytes.
- Handle '$'s in identifiers correctly. Also take multibyte characters into account in identifiers.
- Reduce the use of snprintfcat(or SPRINTFCAT_FIXED macro) as much as possible. Instead use PQExpBuffer library without having to worry about buffer length.
- Use macro MYLOG instead of function mylog in preparation for later changes and unify mylog() and inolog() using level parameter. Enable the compiler to check the format string against the parameter of mylog() by adding __attribute__((format(printf,.,.))) to the declaration of mylog(GCC only). Using this mechanism, check and fix many discordances of parameters.
- Implement myprintf() which prints logs according to printf format and make logs a little easier to read using the macro MYPRINTF() which calls myprintf().
- Introduce token control while parsing. Detect \*select .. into\* or \*select ... for update\* and suppress \*declare .. cursor for\* clause in declare/fetch mode using the mechanism.
- Add __FILE__, __FUNCTION__, __LINE__ to MYLOG.
- Fix an parameter unmatch error which would cause a crash.
- Removed some qlogs, changed some qlogs to MYLOG and added some qlogs.
- Move the implementation of GetExeName() from psqlodbc.c(psqlsetup.c) to mylog.c.
- Remove the GssAuthUseGssapi option completely.
- Fix bug that calls strdup() for NULL pointers.

Per report from Ding, Haiqiang.

- Detect fast shutdown while connecting.
- Put back the behavior when conversion errors from the current locale to SQLWCHAR occur. Simply returns zero length string instead of erroring out.

Per report from Andrus.

- Add level parameter to Commlog/Mylog option of setup program.
- Add __attribute__((format(printf,3,4))) to the declaration of snprintfcat().
- Allow PROCCALL in ReadOnly mode.

Per report from Matej Mihelic.

## 09.06.0410

- Fix buffer truncations. The truncations occurred when concatenating 'RELEASE xxxx...;' and 'SAVEPOINT xxxx....'.

Per reported by Pavel Raiskup.

- Correct the behavior of snprintfcat() on Windows using posix_vsnprintf() instead of _vsnprintf().
- Handle StrLen_or_IndPtr argument of SQLBindParameter() properly when StrLen_or_IndPtr doesn't point to SQL_NTS and conversions between SQLWCHAR and SQLCHAR occur.

This change fixes MSACCESS errors reported by Christian Ullrich and Robert Ball.

- Make quote_table() and ti_quote() thread safe.This change fixes "relation does not exist".

Per report and patch by Scott Beil.

## 09.06.0400

- Reorganize the language conversion between the current locale and unicode.
- Make a function setup_getdataclass() separating from long confusing if-block in convert_text_field_to_sql_c() and clarify the parameters.
- Implement SC_get_localtime() and reduce time()/localtime() calls.
- Visual C++ 14 provides snprintf().
- Fix a crash bug in SQLBulkOperations() under use_declare/fetch off mode.
- Clean up the use of 'internal' member of StatementClass.
- Fix an infinite loop of CC_on_commit. The loop occurs when checking whether cursors are alive using 'MOVE 0' in CC_clear_cursors().
- Fix the bug, skip malloc(0) in build_libpq_bind_params(). malloc(0) seems to return NULL on AIX, whereas it returns non-NULL on Windows or linux.

Per reported by Keith Handlon.

- Add support for foreign tables and matviews in SQLTables.
- Documentation fix for the 'PROTOCOL=' option. It's out of sync with the current driver behavior (since 09.05.0100).

Patch by Jan Wieck.

- Fix more bugs with returning NULL for malloc(0).

Patch by TAKATSUKA Haruka.

## 09.06.0310

- **Fix a crash bug when connecting from MSACCESS(Microsoft Jet)**

Per reported by Robert Ball.
This occurs when MSACCESS(Jet) calls SQLConnectAttr(.., 30002, ..) =\> ucs2_to_utf8() and about to call mylog() with a NULL dereferenced pointer parameter.

## 09.06.0300

- **Implement SQLSet/GetConnectAttr() for some driver specific options.**
- **Modify the code about UNKNOWNS_AS_LONGEST of the Unknown Sizes option so that it works properly.**
- **Revise the handling of show oid column and row versioning option.**
- **Revise the use of pgtype_xxxx() in catalog functions.**
- **Replace pgtype_xxxx() whose 1st parameter is StatementClass with pgtype_attr_xxxx(). **

Also use macros for pgtype_xxxx() calls which have PG_ATP_UNSET, PG_ADT_UNSET or PG_UNKNOWNS_UNSET parameters.

- **Remove the use of PG_STATIC and UNKNOWNS_AS_DEFAULT.**
- **Remove UNKNOWNS_AS_CATALOG of Unknown Sizes option.**
- **Use symbols defined in catfunc.h instead of literal column numbers in SQLGetTypeInfo(), SQLSpecialColumns() and SQLTablePrivileges().**
- **Fixes about SQLDescribeCol() or SQLColAttribute().**
- Report the size of constant strings using Unknown Sizes as Longest.
- Correct the inconsistency between the sqltype of PG_TYPE_TEXT or PG_TYPE_UNKNOWN and the size in case of Unknown Sizes as Longeset.
- **Fix a bug about Unicode driver for ansi apps.**
- **Fix a dangling reference in CC_lookup_characterset() introduced.**
- **Simple implementation of get_environment_setting() on non-Windows platforms. If the codeset part of the current locale is UTF8, set the client_encoding to 'UTF8'. Take \* set client_coding='...' \* into account in check_client_coding().**
- **Revise the handling of client encoding so as not to forget the update of related items(ccsc or mb_maxbyte_per_char).**
- **Change the max byte per char of UTF8 from 6 to 4.**
- **For Unicode drivers, when SQLConnect() or SQLDriverConnect() instead of SQLConnectW or SQLDriverConnectW is called, use the same client encoding as ANSI version of drivers use.Stop using percent-encoding to store the conn_settings option in odbc.ini.**
- **Stop using percent-encoding to store the conn_settings option in odbc.ini.**
- **Add #ifdef UNICODE_SUPPORT where there should be.**
- **Introduce locale_encoding which corresponds to the locale. For non-Windows platforms determine the locale encodings from the current locale.**
- **Make a function convert_text_field_to_sql_c() simply extracting from long confusing code and clarify the parameters for subsequent modifications.**
- **Handle locales in non-Windows platforms and overhaule the language system.**
- **convert bad to use lf_conv here.**
- **Add __STDC_ISO_10646__ check to confirm that wchar_t means unicode.**
- **Error out when SQLSetPos() skips updates.**
- **Don't reset the status of Keyset in case of updates.**

This fixes the bug about repeated updates using SQLSetPos().

- **Correct the inappropriate use of set_nullfield_int2().**
- **Review the handling of OUTPUT parameters in SQLProcedureColumns().**
- If there are OUT, INOUT or TABLE arguments, ignore RETURN values.
- OUT parameters of functions with returning SETOF should be treated as SQL_RESULT_COL rather than SQL_PARAM_OUTPUT.
- Also treat table output arguments as SQL_RESULT_COL because functions returning table are equivalent to using one or more OUT parameters plus marking the function as returning SETOF record (or SETOF a single output parameter's type).
- **Use the same CPPFLAGS as well as CFLAGS/LDFLAGS to build regression tests as used to build driver.Also uchar.h header checking for later use.**

Fix a crash bug when the locale isn't set connection.

## 09.06.0200

- **Start transactons first before calling SQLEndTran().**
- **The failure of libpq_bind_exec() which returns NULL doesn't mean a FATAL error. Also make a check for disconnected connections.**
- **Handle output parameters properly in build_libpq_bind_params.Also handle return values properly.**
- **Make check of connection lost.**
- **Revise recent lost connection check.**

Check the lost connection

- at the beginning of ODBC APIs.
- at the beginning of FE-BE communications using extended protocol.
- **Stop specifying parameter datatype oids in parse message. Unfortunately it is inflexible and rather harmful. Though I don't know if it has much meaning, use cast instead just in order to keep regression test results. It's not necessary to cast any more the 2nd parameter of {call a_b_c_d_e(?, ?, ?, ?, ?)} in odbc-escapes-test. **

## 09.06.0100

- **Optimization of a build system.**

some adjustment and support Visual Studio 2015 for Windows.

- **Use SIZEOF_LONG_INT to check whether SQLROWSETSIZE exists.**

SIZEOF_LONG_INT is defined in UnixODBC headers, while SIZEOF_LONG is defined by psqlodbc's ./configure. In odbcapi.c, we use it to determine what format modifier, %ld or %lld, to use for pointers. (Why don't we use %p?). We should rely on our autoconf check for that. In odbcapi.c, however, the check should match that in the ODBC headers, to determine whether SQLROWSIZE exists, so we should use SIZEOF_LONG_INT.

- **Fix the bug messages handle.**

handle_error_message() and handle_notice_message() were unified into handle_pgres_error() in the wrong way. Unfortunately handle_error_message() never handled notice messages and set positive errornumbers which mean error_not_a_notice in psqlodbc. I renamed the constant CONNECTION_SERVER_REPORTED_ERROR to CONNECTION_SERVER_REPORTED_SEVERITY_FATAL and the constant CONNECTION_SERVER_REPORTED_WARNING to CONNECTION_SERVER_REPORTED_SEVERITY_ERROR so as to avoid confusion.
Reported by Shinji Mecha.

- **Allow setting isolation level before the establishment of connection.**
- **Fixed return proper sqlstate error 08S01 in case of communication link failures.**

Patch by Tsunakawa,Takayuki.

- **Check the existence of directory for logging.**
- **Handle PG_DIAG_SEVERITY_NONLOCALIZED for servers whose version \>= 9.6 so as to detect FATAL message properly.**
- **Now default isolation level is server's default instead of fixed SQL_TXN_READ_COMMITTED.**

Patch by Tsunakawa,Takayuki.

- **Make sure the isolation level is SQLUINTEGER and add the declaration of CC_get_isolation().**
- **Change the default for ExtraSysTablePrefixes to an empty string.**
- **Use lo_lseek64(lo_tell64) instead of lo_lseek(lo_tell) if the server's version \>= 9.3. We are now able to handle \> 2GB BLOBs.**
- **Implement SQL_FECTH_BY_BOOKMARK operation of SQLBulkOperations properly.**
- **Enable SQLBulkOperations in declare/fetch mode using long (\>=12bytes) bookmarks.**

Formerly the driver offered very simple bookmark support -- it is just the current row number. Now the driver offers more verbose bookmarks which contain KeySet information (CTID (+ OID)). Though they consume 12bytes (row number + CTID) or 16bytes (row number + CTID + OID), they are useful in declare/fetch mode.

- **a hack to handle boolean items in VBA with MS Access.**

VBA seems to transform the where condition a_boolean_item=True into ("a_boolean_item" = 1) which causes an ERROR:Operator does not exist boolean = integer . Here transforms it into ("a_boolean_item"='1') which seems safe in anyway.

- **Add a new option 'pqopt' which specifies libpq connection parameters as a conninfo style string.**

The string must be enclosed with braces {} e.g. pqopt={sslcert=... sslkey=... sslrootcert=...} in the case of connection strings. Though host, port, dbname, user, password, sslmode, keepalives_idle or keepalive_interval parameters can be set using this option, they are ordinarily set by other options. When some settings for those parameters conflict with other ordinary options, connections are rejected.

- **Fix a corner case when parsing connection strings enclosed with braces.**
- **As tuple_updated item in AddUpdated(), the parameter should be used. Deriving from other items caused bad results.**
- **Change the default of ByteaAsLongVarBinary from 0 to 1.**

## 09.05.0400

- **Enable COMMLOG and MYLOG button.**
- **Default of \*level of rollback on errors\* is default(statement) not transaction.**
- **Fix the bug SQLGetDescFieldW or SQLColAttributeW mistakenly returns SQL_ERROR.**
- **Move src/\*.exe to exe/\*.exe on Windows.**

Also use fc command instead of diff command on Windows. Fix a compilation error in large-object-data-at-exec-test.c regarding a type declaration in the middle of a code block.
Patch by Michael Paquier.

- **Ignore the difference between CR LF, LF and CR line break when comparing expected and result output.**
- **Prior to Visual Studio 2015 Update 3, the hook functions of type PfnDliHook __pfnDliNotifyHook2 and __pfnDliFailureHook2 were non-const.**

They were made const to improve security (global, writable function pointers are bad). If for backwards compatibility you require the hooks to be writable, define the macro DELAYIMP_INSECURE_WRITABLE_HOOKS prior to including this header and provide your own non-const definition of the hooks.
The following information is from Dave Cramer(davecramer@gmail.com).

- **Fix a regression test some failures.**

## 09.05.0300

- **Largely reduce overhead of localtime() in SQLFetch**

localtime() is a very costly system call causing serious grief on performance of the driver for OLTP-type applications using a lot SQLFetch and this one is being called for all data types when performing an in-line conversion, while it is being used only in the case where some of the date and/or timestamp fields are not initialized. While testing performance of an internal application, this patch has proved to improve the overall performance of an application by 20%.

- **Fix the use and the implementation of getNthValid().**
- **Fix the handling of boundary_should_be_adjusted case when a rowset is cut in the middle of cached rows. Also fix the row info of SQL_ADDed tuples.**
- **Estimate the rowsetSize including deleted tuples correctly so that rowset can be effectively handled.**
- **Set once_reached_eof status when useDeclareFetch=0 so that QR_num_total_read() macro works well.**

Don't forget to call CC_on_abort_partial() when rollback back to a savepoint. Now the driver passes cursor-block-delete test.

- **Refine SQLFetchScroll() for the orientations other than SQL_FETCH_NEXT/PRIOR.**

Discard move_from_the_last stuff and call move_cursor_to_last() instead.

- **Refine cursors with KEYSET using oid or oid alternative as far as possible.**
- **Preparation for handling inheritance.**
- **Convert tableoid to relation name in case of inheritance.**
- **fix buffer overrun in logging, and code cleanup.**

Patch by Tsunakawa, Takayuki.

- **Implement SQL_QUERY_TIMEOUT.**

Patch by Tsunakawa, Takayuki.

- **'for' loop initial declarations are only allowed in C99 mode.**

## 09.05.0210

- **Makefile.am in order to add new test case and expected output to distribution.**
- **Use LoadLibraryEx for gxalib.dll load search path.**

## 09.05.0200

- **Clear the parsed result before executing simple query so that SQLRowCount() returns.**

This fix the bug reported by Walter Willmertinger.

- **Fix NULL dereferences which causes application crash.**

Patch by Tsunakawa, Takayuki.

- **Don't initialize next_in_cache or rowstart_in_cache info when scrolling (block) cursors in declare/fetch mode.**

This fixes the bug reported by John Kew.

- **Correct the detection of eof in useDeclare/fetch mode.**

This change fixes the bug about fetching prior after scrolling next until eof reported by BenS.

- **Fix the bug about MONEY type.**
- **Consider decimal_digits of SQL_TIME (and time field of PostgreSQL).**
- **Don't forget to update num_total_read field of QResultClass record in case 'fetch 0 rows' after 'move'.**

This fixes the bug 'When fetching a row "behind" the rowset by "fetch absolute" only the first ones of the result set can be fetched.' reported by Bernhard Goebel.

- **Make sure that EOF occurs when 'fetched \< fetch requested'.**
- **Correctly handle SQLGetData() when the target type is SQL_C_WCHAR and the buffer is small to get the whole data for some data types such as bool, date, time ... etc.**
- **Refine SQLGetData().**
- Unify midtemp and moneytemp.
- Variable wconverted is no longer needed.
- Pre_convert for PG_TYPE_BOOL is not needed.
- It's better to take the same road even in case of pre_convert.
- **Fixed possible once to build test suite in a different place other than the source code is, it's not now.**
- **CHAR causes a compilation error in some environment. Use char instead of CHAR.**
- **Correctly judge the SQLSTATE 01S06(Attempt to fetch before the result set returned the first rowset) for SQL_FETCH_PRIOR operations of SQFetchScroll.**
- **Checking a flag bit mistakenly resets other flag bits.**

Patch by Tsunakawa, Takayuki.

- **setup.c:test_connection() calls EN_Constructor() twice, leaking small memory.**

Patch by tsunakawa, Takayuki.

- **The existing memory is not freed upon realloc() failure.**

PGAPI_BindCol() doesn't check the failure of extend_getdata_info().
Patch by Tsunakawa, Takayuki.

- **The statement linked list is not properly chained, which throws away some statements.**

Patch by Tsunakawa, Takayuki.

- **LINKMT is not used in the build process.**

ADDL_INC should be ADD_INC. Just a typo. The CLEAN target doesn't delete .pdb files.
Patch by Tsunakawa, Takayuki.

- **Fix a parameter unmatch of snprintf.**
- **In Windows the use of external variables timezone, tzname and daylight are deprecated. Use _timezone, _tzname and _daylight instead.**
- **SQLS(G)etDescRecW instead of SQLS(G)etDescRec for Unicode driver.**
- **The third stricmp() in writeDriverCommoninfo() is useless, because the second one causes the function to return.**
- SC_get_errormsg() definition is repeated twice in succession.
- In info.c:SQLGetInfo(), "len = 0" is unnecessary because len is assigned at the end of the function.
- In execute.c:PGAPI_ExecDirect(), flag doesn't need to be set as its value doesn't change.
- PODBC_PER_STATEMENT_ROLLBACK is not used.

Patch by Tsunakawa, Takayuki.

## 09.05.0100

- **Use libpq for all communication with the server**

Previously, libpq was only used for authentication. Using it for all communication lets us remove a lot of duplicated code. libpq is now required for building or using libpq.

- **Remove support for protocol versions older than 3.**

Protocol version 3 was introduced in PostgreSQL 7.4, so this means that we no longer support server versions 7.3 or older. This simplified the code, making maintenance easier.

- **Remove support for ODBC versions older than 3.51.**

The official binaries have been compiled in 3.51 mode for a very long time, so this has no effect on the official binaries.

- **Avoid one round-trip to the server when establishing connection.**

When connecting to a server, the driver used to issue a query to determine the client_encoding setting being used, but that was unnecessary because all supported server versions send that information as part of the connection handshake when a connection is established. Remove the extra query, which should make connecting over a high-latency link faster.

- **Report max length of 'name' fields correctly.**

PostgreSQL columns of type 'name', used e.g. in catalog tables to hold names of relations and other objects, were reported as having type VARCHAR(64). However, the real max length of a name field is only 63 bytes.

- **Remove 'Optimizer' configuration option**

You can use the generic ConnSettings option with value "set geqo=off", to disable GEQO.

- **Fix title in 32-bit Unicode drivers setup dialog**

The title on the 32-bit Unicode drivers's setup dialog on Windows incorrectly said "ANSI".

- **Don't export private symbols that are not part of the ODBC interface **

This was causing problems when the driver was loaded together with another dynamically loaded library with a function of the same name. This was reported to happen when loading the odbc_fdw foreign data wrapper into a PostgreSQL server, because both the PostgreSQL server and the ODBC driver contain a function called check_client_encoding().

- **Report a sensible SQL_DESC_OCTET_LENGTH value for result set columns of type 'unknown'**

If a query returns a column of type 'unknown', as happens e.g. in a query like "select 'foobar' from table" where the datatype of the constant 'foobar' is not specified, the SQL_DESC_OCTET_LENGTH property of the column was returned as invalid. Report it the same as 'varchar' field with no explicit length, instead.

- **Fix quoting bugs in sending integer query parameters to server**

The drivers used to assume that if a parameter's SQL type is SQL_INTEGER or SQL_SMALLINT, the value does not require quoting when its send to the server. For example, "SELECT ?", with parameter 123 was translated to "SELECT 123", when UseServerSidePrepare was not enabled. However, there was no check that the query parameter in fact contained a valid integer, when replacing the parameter markers with their values. Also, in a query like "SELECT 0-?", a negative value needs to have parens around it, as in "SELECT 0-(-123)".

- **Don't reset autocommit when a connection is established**

If autocommit is disabled on a connection, by calling SQLSetConnectAttr(SQL_ATTR_AUTOCOMMIT, SQL_AUTOCOMMIT_OFF, 0), before connecting with SQLDriverConnect(), autocommit was incorrectly reset back to on when the connection was established.

- **Send datatype information for query parameters, when known**

If a query parameter is bound with a specific SQL type, pass on that information to the server. This makes the behaviour of queries like "SELECT '555' \> ?" more sensible, where the result depends on whether the query parameter is interpreted as an integer or a string.

- **Use libpq defaults for Server, Username and Database settings**

Server, Username and Database settings can now be left empty, in which case the corresponding libpq defaults will be used. The libpq default is to connect to a local server over Unix domain sockets (on Unix systems) or to localhost over TCP/IP (on Windows), if Server is left empty. The default username is the current operating system user, and the database to connect to is a database with the same name as the user. These built-in defaults can be changed by environment variables, however. This is particularly useful for connecting to a local installation via Unix domain sockets, as that is the default when Server is left empty, and was difficult to configure otherwise.

- **Fix bug in parsing E'' literals**

The driver needs to parse a query string to determine whether a '?' character is a parameter marker, or if it's inside a quoted string or a SQL comment. This parsing did not correctly handle E''-style strings.

- **Remove 256 byte limit on the length of NOTICE messages**

There was a built-in limit of 256 bytes on the length of NOTICE messages received from the server. Strings larger than 256 bytes were not returned to the application. That limit has been removed.

- **Fix parsing of strings containing escaped quotes with Parse=1**

This fixes issues in extracting metadata like result set column names, with the Parse=1 option.

- **Fix connecting with a user or database name that contains spaces or quotes **

User and database names were not quoted correctly when building a connection string. A different method is now used for sending those parameters, which doesn't require quoting and escaping.

- **Remove support for so-called "premature execution"**

Premature execution was a method for getting information about a result set of a query, before SQLExecute() was called. That was always dangerous, as any side-effects of the query would happen, even if the application did not call SQLExecute() after all. With protocol version 3, there is a safer way to do this. This also removes the DisallowPremature configuration option, as the driver never does premature execution anymore.

- **Fix buffer overrun when the server reports an error message longer than 4096 bytes**

If the server returned an error longer than 4096 bytes, we would overrun the buffer by two bytes. If you're unlucky, that could lead to a crash. That consistently happened on Windows.

- **Improve parsing of INSERT INTO statements, for @@identity support**

The code that parses INSERT INTO statements, to extract the name of the target table, got confused by values containing dots, and other things. Improve the parsing support to handle a wider range of INSERT statements.

- **Fix crash in SQLTables() function, if search_path was set to a non-existent schema**

The server-side current_schema() function returns a NULL if search_path is set to a non-existent schema, and the driver code was not prepared for a NULL result.

- **Fix buffer overrun when connecting, and KeepaliveTime and KeepaliveInterval were both set**

If the server returned an error longer than 4096 bytes, we would overrun the buffer by two bytes. If you're unlucky, that could lead to a crash, and it consistently did on Windows. Per report from Andrus Moor.

- **Set an error message when password is required to connect.**

In previous versions, if a connection fails because the server requires a password and no password was supplied. Per report from "PSequel Support".

- **Improve parsing of INSERT INTO statements to support @@identity**

Patch by Christian Ullrich.

- **Fix SQL_DATA_AT_EXEC processing for large objects.**

Reported by Vadym Krevs.

- **The server decide if SQL_LONGVARBINARY means a bytea or large object.**

This reverts the behaviour of SQL_LONGVARBINARY parameters.

- **Fix handling of return value in {? = CALL ... } syntax.**

When sending the query to the server, need to use the number of parameters calculated by build_libpq_bind_params(), which excludes the OUT parameter, rather than the original number of parameters. Reported by Haribabu Kommi.

## 09.03.0400

- **Rip out broken retry/timeout logic in SOCK_wait_for_ready.**

At a quick glance, the logic looked like retry with progressive timeout, but it was horribly broken. First of all, the timeout was only used if retry_count was passed as 0. And in that case, the timeout was 0. So retry_count == 0 actually meant "check if data can be read/written without blocking", while retry_count \> 0 meant "sleep until data is available". There was also some code to handle retry_count \< 0, but that was dead code because none of the callers passed a negative value. The hardcoded max. retry count of 30 retries was quite bogus too. Filling the output buffer more 30 times is not necessary an error, and it's not clear that the ssl library could not return SSL_ERROR_WANT_READ or SSL_ERROR_WANT_WRITE more than 30 times. Unlikely, yes, but possible. So, just rip out the retry_count and progressive timeout logic. Replace the retry_count argument with a simple "should block?" argument. I didn't dare to remove the condition that we always wait if SSL is enabled, although I don't understand that at all. But perhaps there's some well-hidden reason for that. Per report from Prakash Itnal, although this just removes the broken code, and won't enable the kind of a timeout that he wanted.

- **Clean up Windows makefiles.**

Get rid of the CPU and CPUTYPE variables in win64.mak. Instead, assume that the TARGET_CPU variable has been set correctly in the environment. TARGET_CPU is set by "setenv" script that comes with the Microsoft Visual Studio C compiler package. It never worked to pass a "CPU=x86" and using a x64 compiler, for example, so seems better to determine the correct target from the environment, than fail with a cryptic error message if the CPU argument and the environment don't match. To build 32-bit binaries with win64.mak, simply do "setenv /x86" before running "nmake -f win64.mak". Similarly, to build 64-bit binaries, use "setenv /x64". It should now be possible to build both 32-bit and 64-bit binaries with win64.mak. Ideally, we could now remove win32.mak altogether, but there are small differences between win64.mak and win32.mak in the build options that they use. I don't understand the differences enough to dare to remove win32.mak yet. The CPU=AMD64 alias for x64 is no longer supported (as the whole parameter is now gone). Also do whitespace & other cosmetic fixes to win32.mak and win64, to make them more similar. This helps when comparing the two with "diff". Remove remains of the long-gone "MULTIBYTE" setting (it was misspelled in win64.mak, anyway)

- **Fix crash if connection is closed while sending a query to the server.**

Some functions reset conn-\>sock to NULL on a socket error, so we must not keep a copy of it in a local variable. Also, SOCK_get_id should check for NULL argument like all the rest of the SOCK_get/put_\* functions.

- **Rewrite the conversion functions between strings and SQL_NUMERIC_STRUCT.**

Aside from making the functions more readable and faster, this fixes a number of bugs:

- When converting a large number from decimal to binary, the least significant byte might be wrong. reported by Walter Couto.
- In binary-\>decimal conversion, a number with small precision but large scale caused a "Floating point exception".
- In binary-\>decimal conversion, building the final string was wrong, picking up "digits" from outside the reserved stack space, if scale was larger than 40
- The param_string buffer allocated for the result of binary-\>decimal conversion was too small.

Also add a test cases for all of these bugs.

- **Fix ODBC function escape for SPACE function.**
- **Make sure that the psqlodbc ANSI driver is ODBC3.5.**
- **Register 64bit XA DLL on installation**

Changes by a patch from Craig Ringer

- **Fix potentially uninitialized local pointer access which causes.**

fatal compilation errors on vs2012/2013 reported by Craig Ringer.

- **Fixed ctype_length() is missing the length for SQL_C_BIGINT and SQL_C_NUMERIC.**

patch by John Smith.

- **Fix access to unallocated memory in IAsyncPG.**

IAsyncPG was deleting its self, then returning an instance variable by value. This is probably going to be safe pretty much all the time, but it's still a memory error, and DrMemory (a Windows valgrind-alike)

- **SQL_NUMERIC_STRUCT was not available until ODBC 3.0.**

Also add a prototype for ResolveNumericParam for readability.

- **Increase digits used to convert from REAL/DOUBLEs to strings so that the reverse conversions can recover original values.**

Patch originally by John Smith.

- **Clear errors for prepared statement for subsequent executions.**
- **Fix the problems using SQLFetch on prepared INSERT with RETURNING clause.**

reported by John Smith.

- **Fix use of server-queried version before connection.**

psqlODBC attempted to use the version that's queried from the server before it was obtained from the server during the connection setup. Because the server version is initialized to 0.0, tests for "server version \>= 7.4" or "server version \>= 6.4" using the PG_VERSION_LT macro were always returning false. Instead, use PROTOCOL_64 and PROTOCOL_74 tests against conninfo. These don't offer any "greater than" form, so just test both. There's little point adding anything prettier when it can all be removed when v1/v2 protocol support is removed soon anyway. The main symptom of this issue was that psqlODBC was sending an invalid protocol message for the v3 protocol, "Q \\0", causing the server to wait for the second half of the length word forever. At connection close, the server would emit:
unexpected EOF within message length word
This issue was observed while tracking down problems with XA transactions in MSDTC failing to commit after a successful prepare because an isolated tx created via getLockedXAConn() got stuck here, but is not confined to that problem.

- **Don't use PG_VERSION_xx() macros in original_CC_connect().**

it's not obtained from the server yet. This may fix another cause of the problem Craig Ringer reported.

- **Fix bug in SQLCancel().**

If one thread was busy executing a savepoint statement, while another thread calls SQLCancel() on the statement, SQLCancel() would try to release the locks held by the other thread. That's extremely racy; if the other thread tries to increment/decrement the lock_CC_for_rb counter at the same time, we could end up releasing the lock to many times or too few times. Also, releasing a pthread mutex from a different thread than the one who acquired it is undefined behavior. AFAICS the DiscardStatementSvp() call in SQLCancel() can be safely removed. It's outright wrong and dangerous if the statement is busy executing in a different thread, and the other codepaths in PGAPI_Cancel() already call DiscardStatementSvp(). Bug report by Jade Koskela.

- **Fixes a NULL pointer dereference occurring when connecting.**

using SSPI authentication (without kerberos, a local Windows user trying to connect to postgres instance on same host). Patch originally by Nikhil R Deshpande.

- **Fix bug with UseDeclareFetch=1 when a transaction is committed before fetch.**

If a server cursor is closed before the application has fetched any rows from the result set, the "base" of the result set's cached rowset was off-by-one. Also add a regression test for the same. This fixes the bug reported by Jan-Peter Seifert.

- **Fix driver name mismatch between 32-bit ODBC app and 64-bit MSDTC host.**

If the 32-bit driver runs on a 64-bit host within a 32-bit app running under SysWow64 then XA transactions will fail to recover. That's because recovery is done by pgxalib.dll which runs with in MSDTC.exe - a 64-bit application. It connects to a DSN supplied by psqlODBC in EnlistInDtc_1pipe during DTC enlistment by the XA resource manager. This DSN uses the driver name of the client's ODBC driver - which is fine so long as the client and MSDTC architectures match. If they don't then MSDTC will fail to connect to Pg, so it'll never resolve transactions. Traces of MSDTC will show RM_COMMIT_DELIVERY_FAILED_DUE_TO_CONNECTION_DOWN events. Traces of pgxalib.dll will show xa_recover(..) being entered, followed by "SQLDriverConnect return=-1".

- **Remove PgDtc_set_property(.., prepareRequestded, 0) which causes a crash in case PREPARE TRANSACTION error.**

The property prepareRequested isn't set anywhere.

- **Add KeepaliveTime and KeepaliveInterval options to specify time or interval for keepalive.**
- **Fix a memory leak check qresult.**

Per report by Pluto Cobain.

- **Get rid of copy and paste code in installer/ and unify them.**

The powershell scripts had lots of duplication. Make the unified code instead. Original patch was provided by Craig Ringer.

- **Clear unused stuff from PgDtc_isolate() function.**

Also add CC_initialize_pg_version() call after CC_copy_conninfo() so as to avoid the trouble caused by early PG_VERSION_xx() calls.

- **Fix race condition in getting the current decimal separator.**

The code to get the current decimal separator was not thread-safe. If two threads concurrently saw that the locale had changed, they might both try to free() the same string. This isn't a perfect fix, there's still a race condition if a thread changes the locale while another thread is running the psqlodbc code. But at least this eliminates the race condition when the locale was changed earlier, not concurrently, and even if it is changed concurrently, this is less likely to crash, depending on the way localeconv() is implemented in libc.

- **Fix bug in building an abbreviated connection string.**

Introduced by the keepalive-patch, which accidentally removed a line from sprintf format string. Caught by a compiler warning.

- **Fix buffer overflow in SQLGetData.**

If a PostgreSQL timestamp column is fetched using SQLGetData, into a SQL_C_CHAR output variable, with size of 20-22 bytes, the driver might overrun the buffer by a few bytes with unusual timestamp values, with year \< 0 or \> 10000. While at it, fix the truncation behavior for date/time/timestamp values so that if the output buffer is too small, we still write what fits and truncate, instead of writing nothing. This is something that one might do on purpose, e.g. if you only want to fetch the year part of a date, you might call SQLGetData() on a date column, with only 4 bytes long output buffer. (although we haven't heard any complaints from the field). Also, if the output buffer is of type SQL_C_WCHAR, but the buffer length is odd, and we have to truncate, we didn't NULL-terminate the string. Using an odd-sized buffer with SQL_C_WCHAR is a pretty unlikely thing to do, but nevertheless I think this is more correct behavior.

- **The function SC_setInsertedTable() prepares an info for subsequent 'select @@IDENTITY' command.**

Take table name like catalog.schema.table into account in the function. Fix the bug reported by Phillippe Champignon.

- **Improve pgxalib.dll(MSDTC support).**
- Add an option which lets xa_open() try to connect to the database immediately. This would cause an error at enlistment in dtc when the authentication method depends not only on the db user but also on the OS user, which means the automatic transaction recovery is unavailable.
- Log the error message in case of SQLDriverConnect() error.
- Improve the logging.
- **Fix the regkey search bug when XARMcreate() causes an error at enlistmentvin DTC.**
- **Additional improvement on MSDTC enlistment.**

Unfortunately the current pgxalib.dll can't recover transactions which use sslmode verify-\[ca|full\] or whose authentication is SSPI, certificate or ident. When MSDTC.exe tries to connect to PostgreSQL it does so under Windows user NETWORKSERVICE, which won't match the username the original user connected to PostgreSQL as. So PostgreSQL will reject the connection.

- **Fix SQLTables column names to be ODBC version 3 compliant.**

In ODBC3, TABLE_QUALIFIER was renamed to TABLE_CAT, and TABLE_OWNER to TABLE_SCHEM. Per report David Hedberg.

- **Add a new dialog page to the setup program and allow the setting of PREFERLIBPQ and XAOPT option.**
- **Add a powershell script buildBootStrapper.ps1 which builds bootStrapper program with some optional parameters.**

Quote the version number of bootstrapper from the configuration xml file unless specified. Also change the name of 32bit MSI in the bootstrapper according to changes of 32bit installer build system. Change buildInstallers.ps1 build the bootstrapper together. Change ALLUSERS from "2" to "1" of the 64bit installer.

## 09.03.0300

- **Fix implicit casts between SQLCHAR and char. Don't rely on -Wno-pointer-sign.**
- **Pass the argument to isalpha/isspace etc. routines as unsigned char.**

Per the C standard, the routine should be passed an int, with a value that's representable as an unsigned char or EOF. Passing a signed char is wrong, because a negative value is not representable as an unsigned char. Unfortunately no compiler warns about that.

- **Use "function(void)" instead of "function()" to declare 0-arg functions.**

"function(void)" is the correct syntax in a function declaration, although in practice compilers accept the latter too. It's OK in a function definition, but change those too for consistency. This fixed by Michael Paquier.

- **Add missing function declarations.**

These are not actually used outside of pgtypes.c, but let's be consistent and declare them in pgtypes.h This fixed by Michael Paquier.

- **Use the PG_CONFIG setting from ./configure cmd line in regression tests.**

If compiling without libpq (configure --without-libpq), then you still need to have pg_config in path to build the regression tests, or specify PG_CONFIG at the make command line.

- **Add more test cases.**

Add a new test case to test ODBC functions deprecated in ODBC 3.0, ODBC catalog functions, SQLGetConnectOption and Avoid deprecated SQLAllocStmt/SQLFreeStmt in regression tests. and more. Per Michael Paquier

- **Don't clear error number when SQLGetDiagRec is called.**

Calls to SQLGetDiagRec are supposed to be nondestructive, per ODBC spec. Also add a test case for that.

- **Fix two UseDeclareFetch bugs.**
- NOTICE messages were not delivered to the application, if they arrived as response to the DECLARE CURSOR statement.
- Array-bound parameters on SELECT-queries caused a "cursor already open" error.

These bugs were found by running the regression suite with UseDeclareFetch=1. It's now clean.

- **Fix crash if connection is closed during CC_send_query_append function.**

This fixed Malcolm MacLeod

## 09.03.0210

- **SSL verify\[-(ca|full)\] is available since 8.4.**

There seems no need to check it. Also there's no need to call lt_dlopen currently.

- **Update EXTRA_DIST in Makefile.am**

Files for the new lfconversion test case were missing.

- **Fix locking in SC_set_prepared**

added ENTER/LEAVE_CRIT_CS calls in SC_set_prepared.

- **Add test case for CTE queries (WITH ...)**

None of the existing test cases covered that. This test case gives a different e rror message than the original one, but it's the same underlying issue.

- **Silence compiler warning.**

SQLGUID format and conn_settings cannot be NULL.
This fixed by Michael Paquier.

- **Fixed POSTGRES_RESOURCE_VERSION variable.**

Pass the content of POSTGRES_RESOURCE_VERSION variable to the resource compiler correctly so that FileVersion and ProductVersion are properly set.

- **Change regression test positioned-update**

Use "exit(1);" instead of "return;" to exit from main().
This fixed by Michael Paquier, at least some compiler on OS X didn't like it.

## 09.03.0200

- **Set TCP keepalive by default.**
- **Fix cursors test case on big-endian systems.**

The SQL_CURSOR_COMMIT_BEHAVIOR property is a SQLUSMALLINT, not SQLUINTEGER. On a little-endian system, you wouldn't notice, provided that the target variable was initialized to 0 before the SQLGetInfo call.
Per report from Christoph Berg that the cursors test was failing on mipsel and other big-endian architectures.

- **Add regression test for SQLBindCol.**

We were already doing SQLBindCol as part of the positioned-update test, but seems good to have one explicitly for it.

- **The driver takes SQL_C_LONG to mean SQLINTEGER rather than "long".**

The regression test was failing on the s390x architecture because of that.
It's big-endian, with sizeof(long) == 8.

- **Revert "When LF-\>CR+LF conversion causes an buffer truncation, suppress the conversion (in case of unicode)."**
- **Refactor utf8_to_ucs_lf.**

A macro is difficult to debug, so turn it into a regular function.
Also, add a new test case for LF-\>CR+LF conversion, to test the bug that Nils Go"sche reported (which was already fixed).

- **Add locking to SQLFreeStmt and SQLFreeHandle.**

This fixes a race condition, where SQLFreeStmt is called while the connection is busy executing another statement.
SC_set_prepared would see that the connection is busy (CONN_EXECUTING), and not issue a DEALLOCATE statement to free the prepared statement in the backend, leaking it.

- **The 2dn argument of SC_set_prepared() is int(enum) not BOOL.**
- **Change to supply non-NULL parameters for SC_set_error().**

## 09.03.0100

- ** Fix uninitialized use of 'allocbuf' variable, in case of out-of-memory.**

Compiler warned about this. If ENLARGE_NEWSTATEMENT macro ran out of memory, it would jump to cleanup routine.
The cleanup would check if allocbuf isNULL, and try to free() it if not.
allocbuf needs to be initialized to NULL before the first ENLARGE_NEWSTATEMENT macro invocation.

- ** SQL_C_SLONG stands for SQLINTEGER not long.**
- ** Change SQL_ATTR_PARAMS_PROCESSED_PTR attribute which is set by SQLSetStmtAttr() from (SQLUINTEGER \*) to (SQLULEN \*).**

This fixes the bug reported by Christopf Berg.
Also verify similar attributes which were changed from SQL(U)INTEGER (\*) to SQL(U)LEN (\*) when 64bit ODBC was introduced.

- ** Reduce the memory usage of ConnectionClass objects by changing their large fixed length text fields to variable ones.**

Because changes are applied to percent-encoded fields this time, password field is also a target of this.

- ** Revise MSDTC support.**

Remove pointlessly complicated AsyncThreads stuff. Instead use _beginthread() to clean up threads.
Make pgenlist.dll from the structure change of ConnectionClass.
The driver dlls exports the functions described in connexp.h which are used by pgenlist.dll.
Isolate the current communication path if necessary.
While an IAsyncPG object is alive, a ConnectionClass object (hereinafter referred to as conn-obj) is assigned to it.
The assignment has to be changed in the following cases.

- SQLDisconnect() is called for the current connection handle which is assigned to an IAsyncPG object.

Allocate another conn-obj and move the current communication path (\*sock\* member of the current conn-obj) to the new conn-obj. The communicaation path is lost from the current conn-obj and the new conn-obj is assigned to the IAsyncPG object.

- Another (global) transaction is about to begin but the current global transaction is not PREPARED yet.

Same as case a) but will open a new communication path for the current conn-obj for the subsequent ODBC API calls.

- Another (global) transaction is about to begin and the current global transaction is already PREPARED.

Allocate another conn-obj and open a new communication path for the conn-obj. The new conn-obj is assigned to the IAsyncPG object only to issue COMMIT/ROLLBACK PREPARED command. communication pass (\*sock\* member of the current ConnectionClass object) to the new object and change the state of the current object NOT CONNECTED. The IAsyncPG object uses new object instead of the current object. In case b) the current object will open a new communication path.

- ** Ignore automatically-generated files in source code with .gitignore.**

This is useful to prevent accidental commit of files that are not wanted in the remote repository.
The original patch was provided by MichaelPaquier. I also added files genearated by VC build tools or WIX tools to .gitignore.

- ** The first cut of psqlodbc setup project. It builds a setup program which can't be done by a single MSI. **

It would install VC++ redistributable, 32 bit psqlodbc driver and 64 bit psqlodbc driver (on 64 bit windows).

- **Change the configure.ac **
- Change checking SIZEOF_LONG not SIZEOF_LONG_INT.
- with_xxxxx (xxxxx is the package name) variables directly instead of the withval variable.
- Improve the help message of configure script.
- Stop linking lib(i)odbc library because the library is unnecessary and rather harmful.

Per report from Pavel Raiskup(postgresql.org/message-id/1769926.65KUyECjFr@nb.usersys.redhat.com).

- Move -Wall -Wno-pointer-sign CFLAGS option specified in Makefile.am to configure.ac.
- ODBC_CONFIG is set when neither unixODBC nor iODBC is explicitly specified.
- ** Silence misc compiler warnings. Also a few comment typo and whitespace fixes.**
- ** CC_Copy is needed if _HANDLE_ENLIST_IN_DTC_ is used, regardless of CLEANUP_CONN_BEFORE_ISOLATION.**

That caused compilation on Windows to fail.

- ** Remove some dead code.(SOCK_clear_error, SOCK_skip_n_bytes)**
- ** Handle turning standard_conforming_strings to off in mid-session.**

We already watched for a ParameterStatus response indicating that standard_conforming_strings was turned on, and acted accordingly, but if it was turned off, we did nothing.

- ** Remove common.o on "make clean"**
- ** Change the default for UseServerSidePrepare to 1.**

The docs have recommended UseServerSidePrepare=1 for server versions 7.4 onwards, so it seems prudent to change the default so that people don't needto remember to specify it manually.
With UseServerSidePrepare=1, the "insertreturning" regression test case behaves better, ie.
SQLNumResultCols() correctly returns the number of columns for an INSERT RETURNING statement, even when called before SQLExecute().

- ** Remove useless 'sync' parameter from prepareParameters() function. It was always passed as TRUE.**
- ** Don't issue a BEGIN when running VACUUM in auto-commit mode.**

Normally in auto-commit mode the driver begins a new transaction implicitly at the first statement, by sending a BEGIN statement. However, some commands, like VACUUM, cannot be run in a transaction block, and you will get an error like "VACUUM cannot run inside a transaction block" from the server. In UseServerSidePrepare=0 mode, the code looks at the first word of the query to determine if the statement is one of the special ones, and if so, didn't begin a new transaction even when auto-commit mode is disabled. However, in UseServerSidePrepare=1 mode, when using SQLPrepare/ SQLExecute to run the VACUUM, that check was not made. Fix that. There was one more related inconsistency between UseServerSidePrepare modes. Without server-side-prepares, if you issued an explicit BEGIN in auto-commit mode, the implicit BEGIN was ont sent. But without server-side prepares, it was. It seems best to send the implicit BEGIN in both cases, because then you get a warning from the backend about the second BEGIN. That's a good thing, because a sane ODBC application should be using the ODBC function SQLEndTran() for transaction control, not explicit BEGIN/COMMIT.

- ** When LF-\>CR+LF conversion causes an buffer truncation, suppress the conversion (in case of unicode).**
- ** Handle SSL client certificate authentication in Windows Schannel security support provider.**

You have to place the certificate file postgresql.pfx (PFX or PKCS12 format) in %APPDATA%\\postgresql folder instead of postgresql.crt and postgresql.key (I wasn't able to find the way to handle PEM format using Cryptography API unfortunately).
You can create the file using the following command.
openssl pkcs12 -export -in postgresql.crt -inkey postgresql.key -out postgresql.pfx (with empty password).

- ** Change Windows installer build system for the next release.**

Change to specify ProductCode for each version so as not to forget to change ProductCode in case of major version up. Remove VC runtime merge modules from the installer(runtime dlls will be installed via psqlodbc setup program).
\[64bit version only\] Use libpq by default Remove GSSAPI support by default

- **Concentrate the settings of Windows build system to an xml file and build binaries or installers with reference to it.**

(configuration.xml) xml file to specify the setting of the build environment. It is automatically generated in winbuild folder as a copy of winbuild/configuration_template.xml when you invoke editConfiguration script firstly.
.winbuild/configuration.ps1 modules to handle the configuration file
.winbuild/editConfiguration.ps1 edit configuration file (GUI)
.winbuild/editConfiguration.bat same as above with a minimized console window
.buildx86.ps1 build 32bit binary
.buildx64.ps1 build 64bit binary
.installer/buildx86-installer.ps1 build 32bit installer
.installer/buildx64-installer.ps1 build 64bit installer

- ** handle private keys of PEM form using CryptoAPI.**

Certificates of PFX form are no longer needed for SSL client certificate authntication.

- **Fix a bug in CC_copy_conninfo() that free()s password item of input source unexpectedly.**

Change CC_copy_conninfo() and copy_globals() so that they copy each item one by one.

- **Fix the newly-introduced CORR_STRCPY and CORR_VALCPY macros.**

They were broken, did not compile. This fixed by Michael Paquier.

- **Add support for verify-ca/full sslmode using Windows Schannel Security Service Provider.**

Root CAs must be installed into Windows Root certificate store beforehand.

- ** VOID is not defined on all systems. Use void instead.**

This fixed by Christoph Berg.

- ** winres.h instead of afxres.h.**

There are some cases (VS 2012 express etc) when afxres.h doesn't exist.

- ** Avoid double-free() bug.**

Spotted by Fortify static analysis tool.

- ** Escape double-quotes in table name correctly.**

When constructing the select/update/delete for current row in a rowset, and the schema or table name contained double-quotes, they were not correctly escaped in the constructed SQL statement. That lead to errors when doing positioned updates. Also, use snprintf and snprintf_add instead of sprintf and strcat in more places. Makes these things look less like buffer overflows to static analysis tools, and make for more readable code anyway.

- ** Construct ctid string correctly for block no \> 2^31.**

Block number is unsigned. Other places where we construct ctid strings we got this right, but not this one. I'm not sure how to trigger this codepath, but I'm sure something funny would happen if you tried to use these functions on large enough tables (\> 16 TB).

- ** Fix buffer overflow in interval parsing.**

Flagged by Fortify static analysis tool.

- ** Check return value of stdup() for out-of-memory.**

There are a lot of little bugs like this throughout the code, but it's start...

- ** Replace calls to my_strcat and my_strcat with snprintf_add.**

my_strcat didn't check for buffer overflow, which Fortify static analysis tool flagged as an issue.

- ** Fix buffer overflow in handling of SQLTables params.**
- ** Use snprintf() instead of sprintf() for safety.**

I believe these instances were in fact safe, because a cursor name has a maximum length.

- ** bufferoverflowu.lib seems no longer needed in recent versions of VC environment.**

removed it from win64.mak. Speocify CUSTOMLINKLIBS=bufferoverflowu.lib from the command line when it is necessary in old VC environment.

- ** Fix memset() call, meant to clear the whole struct.**

Per compiler warning.(psqlodbc.c)

- ** socket: speedup also ipv6 connection**

Call getaddrinfo() with AI_NUMERICHOST if it is ipv4/ipv6 address. For that reason the inet_pton() is better than inet_addr().
This fixed by Pavel Raiskup

- **Call getaddrinfo() with AI_NUMERICSERV because the service is a port number.**
- **Fixed lost mylog.h in Makefile.am.**

This fixed by Pavel Raiskup

## 09.02.0100

1.) Protect shared connection list when making cleanup tasks in EN_Destructor using the patch provided by Michael Kocherov.
2.) Fix a lot of compiler warnings. Most of them were harmless, but some pointed to real, but rare, bugs.
3.) Check SIZEOF_LONG_INT, rather than SIZEOF_VOID_P, when deciding whether SQLROWSETSIZE exists. That's consistent with unixodbc's sqltypes.h.
4.) Check BUILD_LEGACY_64_BIT_MODE instead of BUILD_REAL_64_BIT_MODE. This makes us choose correctly whether we're building a 32-bit or 64-bit version, when building with unixODBC version 2.2.13 or higher.
5.) Fix handling of some out-of-memory situations.
6.) Eliminate recursion when freeing result sets of queries with array-bound parameters. This avoids running out of stack space on SQLFreeHandle, and speeds it up considerably.
7.) Fix memory leak, e.g when SQLNumResultCols is called on a non-SELECT query. This was caused by unintentional multiple evaluation of macro arguments.
8.) Move psqlodbc website's main page, FAQ, and howto pages to a separate git repository. They are no longer included in psqldbc release tarballs.
9.) Fix bug with binding a 5-bytes long string as VARCHAR parameter, with UseServerSidePrepare=0 and BoolsAsChar=1. That combination produced an extra empty result set on execution.
10.) Make the MSI build process of 32bit drivers available in 64bit.
11.) Fix bug with DeUseDeclareFetch=1 and UseServerSidePrepare=1, issue COMMIT commands properly in case of AUTOCOMMIT on mode. per reported by Jack Wilson(ljwilson@digitalav.com).
12.) Don't #include errno.h on Windows. VC10 or later intentionally changed the values of error numbers like EINTR, EWOULDBLOCK.
13.) Allow special characters in the password value of a connection string by enclosing the value by braces({}).
14.) Fixed conflict between winsock2.h and winsock.h in socket.c.
15.)Apply blank date \<-\> null conversion functionality to timestamp type as well.
16.) Fix the \*cursor XXXXXXXX already exists\* error when handling \*with cte\* statements reported by Joe Conway.
17.) Fixed the problem \*Segmentation Fault in Postgres server when using psqlODBC\* reported by Joshua Berry.
18.) Fixed the problem \*UseDeclareFetch=1, Fetch=100, UseServerSidePrepare=1 causes Windows client to intermittently hang\* reported by Jack Wilson.

## 09.01.0200

1.) Use int instead of size_t when condition \>=0 is used.
2.) Add a necessary break in a switch statement etc.
3.) Fix missing constant(SQL_ATTR_PGOPT_FETCH).
4.) Fix a bug about reference count handling for columns info (Bug report by B.Goebel).
5.) Improve the handling of ARRAY type.
6.) Fix a compilation error etc when MULTITHREAD support is disabled.
7.) Don't discard the result of unnamed statements for later SQLDescribeCol or SQLColAttribute calls.(Bug report by Alexandre).
8.) Set rowstart_in_cache properly when closing eof cursors.(Bug report by Alexandre).
9.) Remove columns info of dropped tables ASAP.
10.) Fix the bug which causes a segfault in SQLSpecialColumns when table name is null string (bug report by Terrence Enger).
11.) Fix the bug that when the show OID column option is enabled, SQLColumns() returns "oid" column info even when the column name parameter which is different from "oid" is specified (bug report from Seifert, Jan-Peter).
12.) Take care of an environment variable PGKRBSRVNAME.

## 09.01.0100

1.) SQLStatistics() sets 'D' for the collation column when an reverse index is used.
2.) Fix the bug that PostgreSQL's function calls in queries cause a crash on SQL Server linked servers.
3.) Fix the bug that the first fetch operation doesn't work properly when the operation is SQL_FETCH_ABSOLUTE or SQL_FETCH_LAST.
4.) Revise the handling of decimal point.
5.) Adjust the operations after closing eof-detected cursors.
6.) Before dropping the statement, sync and discard the response from the server for the pending extended query.
7.) Clear col_info(columns info) cache when DROP/ALTER TABLE is called so that later SQLDescribeCol() etc work properly.
8.) Improve the handling of BYTEA type.
9.) Don't clear the columns cache info when they are referenced.
10.) Correct the column size of interval types.

## 09.00.0310

1.) Let SC_forget_unnamed() clear the result in case the statement is not executed yet. It would fix the bug reported by Silvio Brandani.
2.) Fix the bug that strings are copied to a null pointer.
3.) Don't clear the parsed plan in SC_recycle_statement().
4.) Now SQLDescribeCol() can detect the changes of column type or size.
5.) Handle \*with or without oids\* correctly.
6.) Take the environment variable into account.
7.) Use SOCK_get_next_n_bytes() instead of SOCK_get_next_byte().
8.) Add some driver specific options for SQLSetConnectAttr().
9.) Fix compilation errors in case ODBC 2.5.
10.) Fix compilation error on different ODBCVER.
11.) Correct the behavior of SQLSetConnectAttr() for the driver specific options.

## 09.00.0300

1.) Don't propgate the connection level statement options to the internal statements. This fixes an infinite loop reported by Nelson Andre.
2.) Improved a mylog output.
3.) Fix the bug introduced by the previous change reprted by Adrien de Croy.
4.) Divide SC_returns_rows() macro into several categories and make SQLResultNumCols(), SQLDescribeCol() or SQLColAttribute() available
for insert/update/delete .. returning statements.
5.) Initialize flags member in QResultClass before calling QR_set_rowstart_in_cache() per report from Arno Moore.
6.) Applied a patch by Taizo Ito and correct the length of BIT type in Postgres.
7.) Change to read and skip the rest of result data when out of memory occurs while reading tuples so that we can continue to use the connection.
8.) Fix the bug that Access autonumber fields are not detected in 9.0.0200 reported by Arnaud Lesauvage.
9.) Convert large integer strings properly.
10.) Fix the trouble introduced by the change \*Return 0 for the column size when the size of numeric items are unknown\* per report from Marco Gaiarin.
11.) Remove a meaningless if clause. This had a problem with ltdl function.

## 09.00.0200

1.) Fix a bug about sizeof() at idx_fake_oid of info.
2.) Return 0 for the column size when the size of numeric items are unknown.
Also improve the calculation of scale of numeric items when it is not explicitly specified.
3.) Change to use 'if' instead of an inappropriate 'else if' at cursor of convert.
4.) Remember to set permanent flag to holdable cursors on commit with no precedent rollback (to savepoint) operations.
This fixes a crash bug in case of cursor operations across transaction.
5.) Fix a bug about the handling of the SQL_RETRIEVE_DATA option.
Per report by Andreas.
6.) Fix cursor bug introduced by the previous change.
Per report by Andreas.
7.) Move the setting of folder name of libpq or gssapi related dlls from .wxs file to .bat file.
8.) Fix a bug which returns incorrect values for SQL_DATETIME_SUB.

## 09.00.0101

1.) Fix build source of Windows 64bit environment.

## 09.00.0100

1.) Allow password which contains special characters like {,},=,;.
2.) Add a new data source option which makes it possible to use Kerberos for Windows library to reply to GSSAPI authentication request.
3.) Native support for SSPI Kerberos or Negaotiate service. It may be useful for the 64-bit drivers.
4.) Fix an oversight of Memory overflow handling.
5.) Removed "#define SQL_WCHART_CONVERT" which causes a trouble on some platforms.
6.) Removed the use of misused strcat_s together with snprintf_s (bug report from Jap-Peter Seifert) and use strlcat instead of strncat.
7.) Fix a bug about pre-execute behavior in case of protocol v2 or earlier.
8.) Use poll() instead of select() when it's available.
9.) Take comments or line comments in a query into account.
10.) Fix a crash bug on authentication failures.
11.) Take --without-iodbc(unixODBC) configure option into account.
12.) Apply the patch by Peter Crabtree which fixes a crash bug.
13.) Improve the handling of bools_as_char case.
14.) Fix a bug when creating a connection string.
15.) Use pg_get_expr(adbin, ..) instead of unreliable adsrc in pg_attrdef so as to know the sequence name associated with serial items.
16.) Added 64-bit version of installer files.
17.) Introduce pgtype_attr_xxxx functions which take a typmod parameter as well as a type oid parameter as an extension of pgtype_xxxx functions so that SQLColumns and SQLDescribeCol(SQLColAttrinute) could use common functions.
18.) Call PQconnectdbParams instead of PQconnectdb when it's available.
19.) Make cursor open check at transaction end a little more effective.
20.) Added code for SQL_INTERVAL support and refcursor support though they are disabled.
21.) Correct the handling of dynamic cursors so that they are substituted by keyset-driven ones.
22.) Remove a compilation error and some compiler warnings under unixdODBC 2.3 environment.
23.) Make sure the support of the backward-compatibility version of getaddrinfo() family even when _WIN32_WINNT is supplied.
24.) Update win64.mak so that gssapi support is available without libpq.

## 08.04.0200

1.) Fix a column uodatability problem reported by Tom Goodman.
2.) Display SSL mode list properly on setup dialog.
3.) Don't truncate the result of msgtowstr()/wstrtomsg().
4.) Implement ConfigDriver() function.
5.) check of the SQLLEN definition by the unixODBC version by SQLColAttribute.
6.) Take WITH cte staments into account.
7.) Fix a bug about UTF8 handling.
8.) Wait a ReadyForQuery Message after errors correctly.
9.) Fix a problem with {call procedure reported by Wolfgang Pasche.
10.) Cleanups about the handing of unnamed parsed statements and the handling of ODBC escape { .
11.)Link ws2_32.lib in case the compilation environment #defines _WIN32_WINNT and the value \>= 0x0501.
12) Added --with(out)-libpq\[=DIR} option to configure.
13) Revise autoconf/automake so that libpq/ssl header/libs are resolved at configure phase.
14) Use md5.c directly instead of win_md5.c.
15) Suppress some compiler warnings.
16) Fix memory leaks on connection failure (Shouji morimoto).
17) Suppress some compilation errors and warnings.
18) Fix SSL connection timeout.

## 08.04.0100

1.) Avoid a crash on exit when using SSL connections by resetting CRTPTO_xx_callbacks before unloding libpq.
2.) Correct the function name DiscardRollbackState pointed out by Zoltan Boszormenyi.
3.) Correct the value of INDEX_QUALIFIER column which returned by SLQSTATISTICS();
4.) Take domain types into account in SQLColumns() (Thanks to Luiz K. Matsumura).
5.) Take RESTRICT actions into account in SQLForeignKeys() (report from Farid Zidan).
6.) Fix a bug that small negative decimal values are mistaken for non-negative (bug report from Dominic Smith).
7.) Use MSG_NOSIGNAL/MSG_NOSIGPIPE option on send()/recv() to avoid crash on SIGPIPE (bug report from Brian Feldman).
8.) Remove a spurious "." with no trailing digits in timestamp representation (bug report from Brian Feldman).
9.) Rename trim() function in order to avoid conflict of function name(report from Dominic Smith).
10.) Put back the change to add \*read only\* clause for read only cursors.
11.) Improve pgtype_transfer_octet_length().
12.) Fix a bug reported by Milen Manev that SQLExec \*select for a table\* -\> SQLDescribeCol() -\> add a column to the table -\> SQLExec \*select for the table\* -\> SQLDescribeCol() for the added column causes a bad result.
13.) Use strncpy_null() instead of strncpy().
14.) Close (holdable) cursors on commit if possible.
15.) Recycle columns cache info if the size becomes pretty large.
16.) Add a 'verify-ca' and 'verify-full' to the sslmode option via libpq of version 8.4.
17.) Add a functionality to change the directory for logging.
18.) Correct the error code for communication errors.
19.) Correct the conversion between UTF-16 and UTF-8 for non UCS2 characters.
20.) Try to convert (especially connection error) messages using local conversions when they are not valid unicode characters.
21.) Add a textbox to setup dialog to change the directory for logging.
22.) Allow multiple Connsettings statements in connection string by enclosing them by braces({}).
23.) Improve the transactional control under useDeclareFetch mode.
24.) Take the platforms where char is unsigned into account per report from Alex Goncharov.
25.) Improve the handling of UUID type especially to support IMPORT or LINK in MS Access.

## 08.03.0400

1.) GUID forgot to set the value to the buffer.
2.) -Wall was taken as gcc limitation.

## 08.03.0300

1.) SQLGUID type support thanks to Jan-Willem Goossens.
2.) Fix a bug about silently adding a \*for read only\* clause.
3.) Fix a 64bit mode bug about handling of arrays of parameters.
4.) Change the implemetatin of SQLForeignKeys() for 8.3+ servers.
5.) Not commit the transaction too early in useDeclareFetch mode.
6.) Add a cursor open check for SQLPrepare().
7.) Reset the column binding information after SQLMoreResults().
8.) Save the rowset size properly for the FETCH_NEXT operation in case of \>= 3.0 drivers.
9.) Support FE/BE communications on Big Endian platform.
10.) Check strerror_r function's return type.
11.) Suppress some compiler warnings.

## 08.03.0200

1.) Fix a bug in socket which uses a socket variable.
2.) Support column alias without "as" so that links from the SQLServer work.
3.) Take ';' into account when the driver adds "for read only" clause.
4.) Use the E'.. ' notation not only in '=' expressions but also in LIKE expressions.
5.) Change to return milliseconds parts for timestamp fields.
6.) Change to return a specific sqlstate in case of multiple parameters.
7.) Fix bug of the selection not using SSL.

## 08.03.0100

1.) Correct the flow of trial of multi protocols and fix related bugs about handling of connection errors.
2.) Use SSPI service for SSL support when libpq is unavailable.
3.) Fix a bug in copy_and_convert_field() when fetching bookmark columns. This bug could occur in case no suitable? lo type is found.
4.) Improve the parse statement operation so that it detect srf in (from clause).
5.) Correct the COLUMN_LENGTH return value of SQLColumns() for varchar/bpchar type columns (Unicode driver).
6.) Change to not return database name if case of MS Query.
7.) The first cut to use Windows SSPI. The trial to use Schannel service for SSL support.
8.) Be more careful about \<for locking clause\> in UseDeclareFetch mode. "for read only" clause for read only queries for 8.3 or later servers for safety.

## 08.02.0500

1.) Correct the format of Bind message under 64bit environment.
2.) Fixed build of without OpenSSL.

## 08.02.0403

1.) Support SQLColAttribute for MS specific SQL_CA_SS_COLUMN_KEY. Some MS applications use this.
2.) Improve the check of updatability of queries by checking if they have multiple tables.
3.) Reduce the round trip overhead in FE/BE communications(especially in useDeclareFetch mode).
4.) Fix a bug in ResolveOneParam() pointed out by Rainer Bauer.
5.) Add a flag which lets SQLTables() show only accessible tables.
6.) The unicode driver now can handle utf-16 surrogate pairs.

## 08.02.0402

1.) Fix some bugs in case without MSDTC support.
2.) Refine the realloc handling.
3.) Put back the @@IDENTITY implementation so as not to use lastval().
4.) Change SQLColumns() to return correct column length in the Unicode driver.
5.) Remove the connection count limitation.
6.) Fix Protocol=7.4--1 notation (should be Protocol=7.4).
7.) Fix a typo in socket.c (bug report from Rainer bauer).
8.) Add CC_set_autocommit to psqlodbc(a).def files.
9.) Handle Standard_conforming_strings.
10.) Handle standard_conforming_strings also in case via libpq.
11.) Fix a bug which doesn't free connection list properly.
12.) Fix DelayLoadDLL was made explicit of psqlodbc.proj file.

## 08.02.0401

1.) Fix a bug which checking join is confused by CR+LF.
2.) Handle AUTOCOMMIT mode more carefully in a distributed transaction so as not to issue COMMIT unexpectedly.
3.) Allow the UNIX domain configuration (the same as libpq).
4.) Fixed the automake/autoconf scripts.(by Peter Eisentraut)

## 08.02.0400

1.) Fixed control binding of SetField problem.
2.) Fixed pgenlist.h losts to the release package.

## 08.02.0300

1.) Allow non-admin or Vista users to create log files in the home directory.
2.) Fix an index over bug which causes a crash or an unexpected result.

## 08.02.0205

1.) Append DETAIL messages to GetDiag...() messages.
2.) Use SQL_SUCCEEDED macros so as to simplify the code.
3.) Use lastval() function to replace IDENTITY on 8.1 or later servers.
4.) Remove WSAStartup() and WSACleanup() from DllMain.
5.) Load libpq from the driver's folder.
6.) Use QR_get_value_backend_int/_text() funcs instead of QR_get_value_backend_row().
7.) Improve the implementation of SQLSetPos(.., SQL_ADD/SQL_UPDATE) using the 8.2 new feature INSERT/UPDATE .. returning.
8.) Seaparate DTC code as a Delayload DLL.

## 08.02.0204

1.) Configure the combination of time.h and sys/time.h.
2.) Treat the tables in information_schema as system tables.
3.) Correct the precision of SQL_NUMERIC_STRUCT.
4.) Change the default max varchar size from 254 to 255.
5.) Reset the fields information properly in case of SQLMoreResults.
6.) Implement SQLDescribeParam() also in case of multi-command queries.
7.) Handle dollar-quotes more properly.
8.) Provide a make option to link dynamic multithread library.
9.) Set the default nullablity to TRUE.
10.) Parse command delimiters(;) more correctly.
11.) Use QR_get_value_backend_text() or QR_get_value_backend_int()
12.) instead of QR_get_value_backend_row().
13.) Apply Parse statement or disallow premature properly.
14.) Reset current_schema cache in case 'set search_path ..' command is issued.

## 08.02.0203

1) Fix a bug which forgets unnamed plans too early especially when handling large objects.
2) Don't treat characters whose value \>= 128 as alphanumeric in case of conversion of binary data to bytea.
3) Change ConfigDSN() so that it takes the options in Setup Dialog page 1 into account.
4) Simplify the memory management of statements'columns info so as to prevent memory leaks or a crash in parse_statement etc.
5) SQLTables("", SQL_ALL_SCHEMAS. "", ..) now returns a list of valid schemas.
6) SQLTables("", "", "", SQL_ALL_TABLE_TYPES) now returns a list of valid table types.
7) SQLGetInfo SQL_DATABASE_NAME now returns the database name.
8) Improve the automatic setting mechanism of the client_encoding for Windows code page 125x (ANSI drivers only).

## 08.02.0202

1) Change to use NULL indicator instead of the length buffer in SQLFetch.
2) Fix long -\> serial conversion error in MS Access.

## 08.02.0201

1) Ditinguish the indicaitor and the octet_length field of APD clcearly.
2) Handle @@IDENTITY more generally.
3) Take outer join into account so as to evaluate nullability.
4) Fix a bug about Keyset-driven cursors.

## 08.02.0200

1) Fix some bugs or warnings on 64 bit OS.
2) Avoid backend crash caused by Execute Requests for committed holdable cursors.

## 08.02.0105

1) SQLStatistics now returns indices based on expression also.
2) Add a TEST button on the setup dialog.

## 08.02.0104

1) Take 64bit mode into account for the format parameter of (s(n))printf, sscanf etc.
2) getpid() instead of _getpid()
3) SQLGetInfo(SQL_NULL_COLLATION) now returns SQL_NC_HIGH instead of SQL_NC_END
4) Remove the function SQLParamOptions from ODBC3.0.

## 08.02.0103

1) Improve the handling of connection error messages.
2) Add an option to convert empty strings to NULL.
3) Handle domain type as the basetype.
4) Fake MSS in case of not only SQLExecute but also SQLParamData.
5) Prevent SQLColumns from displaying system columns.
6) Unload delayLoaded libraries on dll detach (not on disconnect time).
7) Fix a SQLGetDiagField crash bug.
8) Fix a insertion count bug.
9) Take win98 cases into account a little.

## 08.02.0102

1) Compensate a loss of report of being Jet when using MS Access.
2) Add NULL \<-\> "" date conversion function for FOXPRO and
revise parse/describe/execute mechanism.
3) Miscellaneous type changes for 64 bit drivers.

## 08.02.0101

1) Delayload import XOLEHLP.dll so that the driver can be loaded
without the existence of the dll.
2) Fix a simple password authentication bug.
3) Fix a buffer overrun bug which prevented the connection phase
from retrying another version appropriately.
4) Handle multi-addresses of a specified host properly.
5) Refine the socket handling(connect, recv, send).
6) Display more appropriate error messages in the connection phase.

## 08.02.0100

1) Return to Unicode/ANSI driver distribution as some users still find one works better than the other for them.
2) Improve connection error message in case of invalid protocol characters.
3) Initial value has set MSDTC=no of VC6 (Support of MSDTC is only VC7 and VC8)
4) Addition which is a driver name in a resource (Unicode or ANSI)

## 08.02.0007

1) Fix some SQLPrimaryKey, SQLForeignKey bugs.
Fill PK_NAME or FK_NAME columns.
Return right update_rule values.
Remove duplicates.
2) Handle SQL_ALL_SCHEMAS parameter in SQLTables.
3) Handle unaligned indicator/length buffers more properly.
4) Fix a bug in ProcedureColumns in case of set returning functions.
5) Fix a buffer overrun in handle_notice_message (Bart Samuel)
6) Fix a output parameters problem (Bart Samuel)
7) Hold the connection lock while a rollbackable statement running.
8) Add Extra Opts option to the DSN option setupdialog.

## 08.02.0006

1) Add an option to fake Microsoft SQL Server which would improve SERIAL type handling.
2) Add support for LOGIN_TIMEOUT.
3) Improve Statement error handling about the reference of Connection error.
4) Improve the handling BIGINT type in the OSs without having strtoll().
5) Support ODBC CONVERT scalar functions in some cases.
6) Close qlog, mylog files on detach dll.
7) Improve communication performance in case of the driver's original socket.
8) Fix send a close
9) Support of IPV6.

8.2.0003-8.2.0005 was skipped by the situation.

## 08.02.0002

1) SQL injections via ODBC catalog function calls.
2) Fix SQLNumParams problem related to literal or dollar quote.
3) Call libpq in case of Kerberos authentication.
4) Add E' before literal for after 8.1 severs.
5) Return the correct error message in case of no password.
6) Take E'...' literal expression into account.
7) Fix an SQL_C_WCHAR -\> numeric type conversion problem.
8) Refine the handling of io or output parameters.
9) Refine the dollar quote handling.
10) Fix the client_encoding mismatch problem.
11) Fix for SQLStatistics returns UNKNOWN instead of real column names.

## 08.02.0001

1) updated CVS tip to the REL-07_03_ENHANCED branch
2) updated the installer for the single driver distribution
3) standardised various filenames that were previously based on build types
4) standardised the build on ODBC version 3.51

Release notes for older versions are here (release-7.3.html)

## 07.03 enhanced branch (7.3.0251 to 7.3.0261)

Releases from this point onwards are based on the REL-07_03_ENHANCED code branch of psqlODBC - please see http://archives.postgresql.org/pgsql-odbc/2006-02/msg00131.php for further details.

The following changes are based on the 07.03 codebase

```text
[7.3.0261]

1.Handle the conversion from text-like field to SQL_C_BINARY more properly.
2.Make buffer extension in SQLPutData more effective.
3.Reply SQL_CONVERT_xxxx correctly for SQLGetInfo request.
4.Reply DBMS_NAME, DBMS_VERSION correctly for SQLGetInfo request.
5.Not call show max_identifier_length in PG 7.4.
6.Change adjustLikePattern() to take literal quote(') into account.
7.Fix a bug in memory debug routine.
8.Change the multibyte encoding list to match that of the current
  official driver.
9.Change SC_clear_error() to call CC_clear_error() also.
10.Change the length values returned when they are unknown for
   SQLDescribeCol or SQLColAttribute requests.

[7.3.0261]

1.Fix the handling of *too small buffer* in the Unicode version.
2.Fix the behavior of DiscardStatementSvp which resets the status too early.
3.Fix the bug in PGAPI_ParamData which fails to count the number
  of parameters.
4.Allow blanks in password.
5.Add an option to force abbreviation of connection string.
6.Fix the handling of "PROTOCOL=x.x-x" in the connection string.
7.Fix the loadlib module of *nix.

[7.3.0260]

1. Change delay load import library mechanism(libpq,openssl)
2. Compile Optimization correspondence.
3. SQLForeignKeys ResultSet accuracy correspondence.

[7.3.0258]

1. bug fix: SQLBulkOperations rollback option.
   There was a case where a rollback was not published in SQLBulkOperations
   as option specification at the time of error generating.

[7.3.0257]

1. Fault correction of the division SQLGetData to SQL_C_WCHAR.

[7.3.0256]

1. SQLSetPos does not position to current-row to renewal of unblock cursor.
   (Data is unacquirable by SQLGetData etc.)

[7.3.0255]

1. bug fix: leak of a return value clearance
2. Correspondence Windows English Dialog.
3. Changes into the libpq link method.

[7.3.0254]

1. Setting menu of SSLMODE is added.
2. Correspondence to domain type lo (an approvement is still required).
3. bug fix: LIBPQ version cancellation request transmitting correspondence.
4. Correction of the exclusive control between threads of SQLCancel

[7.3.0253]

1. Compilation of escape usage.
   (preliminaries corresponding to a literal-escape abolition schedule)
2. Correspondence of libpq and openssl.
3. SQLProcedureColumns()RESULT_COLS row is outputted.
4. bug fix: server-side prepare the number check of parameters.
5. bug fix: parameter bind without a parameter marker is disregarded.
6. bug fix: Retrying without carrying out a select operation to EWOULDBLOCK of socket/SSL-read.
7. Abolition of abolition in manual_result mode, TupleList, and TupleNode employment

[7.3.0252]

1. Bug fix: Multi-byte employment by a table name etc.
2. The text (varchar/char) type key assignation was enabled by MS-Access.

[7.3.0251]

1. Suppression of SQLColumnPrivilege support
   It rejects using information_schema.column_privileges.
2. Binary mode is used for a bytea type parameter value setup.
   (Performs by the sequence of SQLPrepare->SQLExecute by server_side_prepare employment)
3. Coexistence of LO type and bytea type.
   When the parameter of LongVarBinary exists not by SQLPrepare->SQLExecute but by
   SQLExecDirect at the time of direct dispatching, the Parse/Describe function of
   a protocol 3 is used, the model in saver of LongVarBinary is acquired beforehand,
   and a bytea type and LO type are recognized.

[Feature of Driver7.3.025x]

1. Correspondence protocol 3
   Options, such as client encoding, are set up by the start-up packet.
   This makes the most of the mechanism of Parse/Bind/Execute.
   .The outfit of SQLDescribeParam
   .PREPARE/EXECUTE is changed from the command base to the protocol base.
   .FETCH command is changed to an Execute request as it has come out.
   .Moreover, bytea and lo type coexistence is possible.
   .Others...

2. Enhancement in declare/fetch mode (7.4 or later)
   Even if a certain renewal occurs on the way by holdable cursor exploitation,
   a commitment is possible in comfort.
   Moreover, the static update cursor was supported.
   (Only for SQLSetPos correspondence, SQLBulkOperation are un-supporting)
   Bug fix of the cursor which can be updated.

3. Rollback support of a syntactical unit at the time of an error.(8.0 or later)
   Can choose from three Transaction module,Statement module,Nothing.
   These can be specified by data source setup.

4. Output parameter support (8.1 or later)
   Corresponded to the output parameter of the function introduced by 8.1.
   (Only the return value of a function was supported before.)
```

## 08.01.0200

psqlODBC 08.01.0200 contains only documentation changes over the 08.01.0108 development build.

- Notes: psqlODBC 08.01.0108

1) fix most warnings during build in x86_64 environment
2) fixed point of failure on x86_64 boxes
3) fixed autocommit = off behaviour with starting transactions when needed
4) quick hack againist access violation with Disallow premature - this rarely used feature is still broken, but should no longer crash
5) report correct SQLSTATE in SQLGetDiagField and SQLGetDiagRec

- Notes: psqlODBC 08.01.0107

1) fix next problem with calling implicit rollback in bad time
2) detecting transaction commands into if branch which mean backend successfully done the command. add support for "start transaction"
3) fix bug when mylog output can't be created
4) fix problem with SQLSetPos
5) fix problem with column length in CC_mapping
6) fix - typelen could be less then zero not only -1

- Notes: psqlODBC 08.01.0106

1) fix problem with getting long text in unicode driver
2) fix sqlstate in case of error in statement
3) doesn't call rollback in autocommit off or in manual transaction
4) remove obsolete parameter protocol

- Notes: psqlODBC 08.01.0105

1) fix problem with rollback aborted queries
2) SQLColumns or SQLColAttribute may return bad answer when Show system tables is turned off
3) adds support for ; delimited options in ConfigDSN
4) fixes problem with binding parameters and SQLCancel without SQLFreeStmt

- Notes: psqlODBC 08.01.0104

1) add commit after set basic options in SQLDriverConnect when autocommit is turned off
2) driver doesn't fail when there isn't bind enough parameters
3) collattributes doesn't work since switch to libpq.
There is still problem with select '' as xx from table
4) SQLTables after SQLExecDirect has problem with GetData for all rows
5) grow MAXKEYLEN for SQLConfigDataSource
6) repair behaviour of more queries in one statement

- Notes: psqlODBC 08.01.0103

1) RowCount problem in SELECT
2) Server side prepare - but only first run in allocated statement
(http://pgfoundry.org/tracker/index.php?func=detail&aid=1000460&group_id=1000125&atid=538)
3) Table names repeated in BDE with usedeclarefetch=1
4) Binding parameters are now freed in SQLCancel
5) Skip fetching data for commands

- Notes: psqlODBC 08.01.0102

1) Server side prepare now works correctly.
2) A bug in SQLTables that shows up in Borland SQL Explorer in
3) Declare/Fetch mode has been fixed.
4) A number of inconsistent internal APIs have been cleaned up. These
issues only showed up on some OS's.
5) Correct value returned by SQLGetInfo for
SQL_CATALOG_LOCATION/SQL_QUALIFIER_LOCATION. This prevented use of the
driver in Visual Studio 2005.

The last four numbers will represent the build. If the last 2 digits are
both zero, a stable version is indicated. If the last two digits are
non-zero, it is a development snapshot.
So, starting with the next stable release, we will have:
08.01.0200 - Stable
08.01.0201 - Development
...
...
08.01.0299 - Development
08.01.0300 - Stable
Of course, we won't necessarily have 99 snaphosts between stable releases!

- Notes: psqlODBC 08.01.0101

This release fixes a serious problem in non-declare/fetch mode where
recordsets over the configured declare/fetch cache size were returned
incorrectly. It is advised that all users of v08.01.0100 upgrade as soon
as possible.

## 08.01.0100

This release represents a major change to the driver over previous versions;
in particular, the network code has been replaced with the PostgreSQL libpq
library. This allows us to more easily take advantage of updates and new
features that might be introduced to the PostgreSQL wire protocol, and also
allowed us to upgrade straight away to the version 3 protocol which was
previously unsupported. We were also able to add SSL support, as well as
Kerberos authentication support.

\>From this release, two versions of the driver are provided for Windows,
'PostgreSQL ANSI' which supports single and multibyte applications through
the ANSI ODBC API, and 'PostgreSQL Unicode' which provides Unicode support
through the Unicode ODBC API. On Unix systems, the driver type may be
selected via a configure option.

psqlODBC may be downloaded from http://www.postgresql.org/ftp/odbc/versions/
in source, Windows Installer, merge module, and basic zip file formats.

Please post any bug reports to the pgsql-odbc@postgresql.org mailing list.

I'd like to take this opportunity to thank all those involved with the
development, testing and bug fixing of the updated driver.
PostgreSQL Core Team

- Notes: psqlODBC 08.00.0102

This is a bug fix release
of the pre-libpq version of the driver, specifically to fix a bug
affecting Unix users
(http://gborg.postgresql.org/project/psqlodbc/bugs/bugupdate.php?1176)

## 08.00.0100

The driver is available in source form, as well as a dll, merge module
and msi installer for Windows.

Regards, Dave.

- Notes: psqlODBC 08.00.0005

This version
contains a some recent fixes, and is packaged in a new installer built
entirely using open source tools (specifically, the Wix toolkit).

- Notes: psqlODBC 08.00.0002

This version of the driver is a minor update
with a fix to the string sizing code in SQLGetInfo, and removal of the
need for tables to be in the search path or public schema for them to be
returned by SQLTables.

- Notes: psqlODBC 08.00.0001

The purpose of this version is to try to get something stable, with
proper schema/without OID support ready for the 8.0 release
(particularly the win32 release). To that end, this release is mainly a
quick cleanup of the following:

- GUI cleanup. Dialogues should behave better now and not have unlabeled
buttons or move around the screen in strange ways.

- Updateable Cursor support. This is largely experimental and is (I
believe) the cause of a least a couple of stability issues in the recent
snapshots. In this release it is marked 'experimental' on the setup
dialogue (only in English, if anyone can do the Japanese version, please
send a patch) and turned off by default.

I'd appreciate it if ppl could test it a little with Updateable Cursors
\*turned off\* and report any bugs.

## 07.05.0001

This is version 07.05.0001. For those that don't know or don't recall
how the versioning works, the major and minor number track the latest
release of PostgreSQL that the driver is expected to work with. The
revision number is a bit more complex. The first two digits are the
version number, where even numbers are development versions, and odd are
release. The last two digits are the build number.

In other words, this driver is build 01 of development version 00, and
is expected to work with PostgreSQL 7.5dev. :-) The leading zeros are an
ODBC thing...

## 07.03.0100

I'm pleased to announce the long awaited new version of psqlODBC. This
release represents a major change in the packaging and distribution of
psqlODBC. In particular the following points should be noted:

1) The build number will now be used to indicate both the release number
(first 2 digits), and snapshot build number (last 2 digits). this
release is 0100, or release 1, snapshot 0. The first development
snapshot will become 0101, the second 0102 and so on. The next official
release should be 07.03.0200.

2) With this release, the ODBC 3 driver is now the default. The
filenames, driver names and their capabilities are as follows:

psqlodbc.dll PostgreSQL ODBC3.0 Level
driver
psqlodbc25.dll PostgreSQL Legacy ODBC2.5 Level
driver
psqlodbc30w.dll PostgreSQL Unicode (Beta) Beta quality ODBC3.0
level driver with Unicode support

3) The 3 drivers are no longer self contained. psqlodbc.dll is used as
the setup dll for all three drivers, hence no matter how you
redistribute or install the drivers, you should always include this
file.

In addition, this driver fixes an annoying problem with recent builds of
PostgreSQL on Redhat systems that have a particularly long compiler
version string that caused a buffer overflow resulting in a GPF on
Windows upon connection to the database.
The driver is released under the LGPL, and can be downloaded from the
Downloads page on the website at
http://gborg.postgresql.org/project/psqlodbc/projdisplay.php

## gborg.postgresql.org(This is the past history.)

1.33 by hinoue Annotate
Thu Feb 5 09:11:44 2004 (2 weeks, 3 days ago)
Changed since 1.32: +3 -3 \[Select for Diff\]
Diffs to version 1.32 (long / unified)
Diffs ignoring whitespace to version 1.32 (long / unified)
\[7.3.0208\]
1) Change catalog functions to search 'public' schema if a user
tries to search the user named schema and finds no record to
return.
2) Set the statement status to STMT_FINISHED(not STMT_PREPARED)
if the pre execution causes an error.
3) Adjust null terminator for SQL_C_WCHAR type.
4) Change getCharColumnSize to return max size when the
statement has no result.
5) Cache the number of parameters for statements.

1.32 by hinoue Annotate
Tue Jan 6 09:58:22 2004 (46 hours, 12 minutes ago)
Changed since 1.31: +3 -3 \[Select for Diff\]
Diffs to version 1.31 (long / unified)
Diffs ignoring whitespace to version 1.31 (long / unified)
1) Correct the handling of SQL_C_ULONG (for \*nix).
2) Prevent plan deallocation errors when the transaction
is in abort status.
3) Avoid a connection failure when notice message arrives.
4) Improve the handling of mutex(critical section).
5) Correct the cursor open check.
6) Change the Unicode driver to set the NULL terminator
of SQL_C_WCHAR type data properly.
7) Add some m(re)alloc error check.
8) Add proper cleanup steps for some functions.
9) Return proper min & max scale for timestamp data type.
10) Return proper scale for timestamp data fields.
11) Fix the bug that .009 numeric generates .9 output. (George A.J)

1.31 by hinoue Annotate
Tue Dec 9 05:01:38 2003 (44 hours, 22 minutes ago)
Changed since 1.30: +3 -3 \[Select for Diff\]
Diffs to version 1.30 (long / unified)
Diffs ignoring whitespace to version 1.30 (long / unified)
\[7.3.0205\]
(for \*nix)
1. Detect -lsocket for some platforms.
2. Handle unix domain sockets.
3. EINTR safety for send/recv.
4. Set TCP_NDEALY option for inet connections.
\<1-4: thanks to Hartmut Raschick\>
5. Use recursive mutex if possible.
6. Add descriptor.c to Makefile.
(for Windows)
7. Automatic setting of client encoding for latin1(9).
(common)
8. Avoid those notorious core dumps when logging on hitting
"null" data...
\<8: thanls to Hartmut Raschick\>
9. Removed a static variable for thread-safety.
10. Improve the performance of keyset-driven fetch operation.
11. Map (var)char type to SQL type more properly.
12. Change create_params for NUMERIC type to (precision, scale).
13. Add type cast to remove some compiler warnings.

1.30 by hinoue
Wed Nov 12 05:15:21 2003 (8 days, 1 hour ago)
Changed since 1.29: +3 -3 \[Select for Diff\]
Diffs to version 1.29 (long / unified)
Diffs ignoring whitespace to version 1.29 (long / unified)
\[7.03.0204\]
1) Clear statements' cursors on commit/rollback.
2) Change SQLColumns, SQLTablePrivileges to take show_system_tables
option into account.
3) When an ODBC 2.x application working with an ODBC 3.x driver
1.calls SQLExecDirect, SQLExecute, or SQLParamData, and a searched
2.update or delete statement was executed but did not affect any
3.rows at the data source, the ODBC 3.x driver should return
4.SQL_SUCCESS. When an ODBC 3.x application working with an ODBC
5.3.x driver calls SQLExecDirect, SQLExecute, or SQLParamData
6.with the same result, the ODBC 3.x driver should return SQL_NO_DATA.

1.29 by hinoue
Mon Nov 10 02:10:07 2003 (10 hours, 1 minute ago)
Changed since 1.28: +3 -3 \[Select for Diff\]
Diffs to version 1.28 (long / unified)
Diffs ignoring whitespace to version 1.28 (long / unified)
\[7.03.0203\]
1) Add conversion from text to SQL_C_BINARY(bug report from Brad Wilson).
2) Change SQLColumns, SQLTables etc to initialize the statement handle
properly(bug report from Yutaka Tanida).
3) Improve the handling of mutex under \*nix(bug report from Steve Wampler).

1.28 by hinoue
Wed Nov 5 20:35:02 2003 (4 days, 15 hours ago)
Changed since 1.27: +3 -3 \[Select for Diff\]
Diffs to version 1.27 (long / unified)
Diffs ignoring whitespace to version 1.27 (long / unified)
\[7.03.0202\]
1) Improve SQLColAttributes(SQL_COLUMN_DISPLAY_SIZE) (bug report from Benjamin Riefenstahl).
2) Correct EN_set_odbc3 macro (bug report from tomas@nocrew.org(Tomas Skäre)).

1.27 by hinoue
Sat Oct 25 00:19:23 2003 (2 weeks, 2 days ago)
Changed since 1.26: +3 -3 \[Select for Diff\]
Diffs to version 1.26 (long / unified)
Diffs ignoring whitespace to version 1.26 (long / unified)
\[7.03.0201\]
1) Revise the handling of descriptors and implement SQLCopyDesc.
2) Handle data_at_execution columns for SQLSetPos or SQLBulkOperations.

1.26 by dpage
Wed Oct 22 09:07:25 2003 (2 weeks, 5 days ago)
CVS Tags: REL-07_03_0200
Changed since 1.25: +3 -3 \[Select for Diff\]
Diffs to version 1.25 (long / unified)
Diffs ignoring whitespace to version 1.25 (long / unified)
Version number bump.

1.25 by hinoue
Sun Oct 19 22:37:42 2003 (3 weeks ago)
Changed since 1.24: +3 -3 \[Select for Diff\]
Diffs to version 1.24 (long / unified)
Diffs ignoring whitespace to version 1.24 (long / unified)
\[7.03.0116\]
1. Fix a memory leak in case of updatable KEYSET_DRIVEN cursors.
2. Change SQLMoreResults to initialize the cursor position.
3. Hopefully, SQLDescribeCol() returns a more appropriate
error code(SQLSTATE).

1.24 by hinoue
Fri Sep 19 05:25:17 2003 (7 weeks, 3 days ago)
Changed since 1.23: +3 -3 \[Select for Diff\]
Diffs to version 1.23 (long / unified)
Diffs ignoring whitespace to version 1.23 (long / unified)
1) Correct the return info for SQLGetInfo(.., SQL_CURSOR_COMMIT
(ROLLBACK)_BEHAVIOR) call.
2) Explicitly reject the SQLBrowseConnect call.

1.23 by hinoue
Mon Sep 15 04:25:03 2003 (8 weeks ago)
Changed since 1.22: +3 -3 \[Select for Diff\]
Diffs to version 1.22 (long / unified)
Diffs ignoring whitespace to version 1.22 (long / unified)
1. Serialize the connection use for communication(multi-thread).
2. Let escape strings case-insensitive.

1.22 by hinoue
Tue Sep 2 07:25:53 2003 (2 months, 1 week ago)
Changed since 1.21: +1 -1 \[Select for Diff\]
Diffs to version 1.21 (long / unified)
Diffs ignoring whitespace to version 1.21 (long / unified)
Fix a bug when handling data_at_execution parameter array
reported by Jol Valentine \<jolv@genaware.com\>.

1.21 by hinoue
Wed Aug 27 06:17:53 2003 (2 months, 2 weeks ago)
Changed since 1.20: +3 -3 \[Select for Diff\]
Diffs to version 1.20 (long / unified)
Diffs ignoring whitespace to version 1.20 (long / unified)
1) Fix a bug on SQLSetStmtAttr(.., SQL_CONCURRENCY) reported by Shachar Shemesh.
2) Apply a patch to changes the storage type of the debug "func" variables
to be stored in the constant area of the program(Shachar Shemesh).
3) Correct the column size in case of bytea as LO.

1.20 by hinoue
Wed Jul 30 21:57:50 2003 (3 months, 1 week ago)
Changed since 1.19: +3 -3 \[Select for Diff\]
Diffs to version 1.19 (long / unified)
Diffs ignoring whitespace to version 1.19 (long / unified)
1) Distinguish the rowset size for SQLFetch(Scroll) from that for
SQLExtendedFetch.
2) Implement SQLGetDiagFieldW() for the Unicode driver.

1.19 by hinoue
Fri Jul 11 06:47:17 2003 (4 months ago)
Changed since 1.18: +3 -3 \[Select for Diff\]
Diffs to version 1.18 (long / unified)
Diffs ignoring whitespace to version 1.18 (long / unified)
Improve SQLGetDiagField so that an MFC application reports
error messages properly(bug report from Silvio Scarpati).

1.18 by hinoue
Wed Jul 9 04:09:11 2003 (4 months ago)
Changed since 1.17: +3 -3 \[Select for Diff\]
Diffs to version 1.17 (long / unified)
Diffs ignoring whitespace to version 1.17 (long / unified)
Add quotes around table names to use ::regclass in parse.c .

1.17 by hinoue
Sun Jun 29 23:51:24 2003 (4 months, 1 week ago)
Changed since 1.16: +3 -3 \[Select for Diff\]
Diffs to version 1.16 (long / unified)
Diffs ignoring whitespace to version 1.16 (long / unified)
Change SQLGetFunctions to contain ODBC3 APIs.

1.16 by hinoue
Thu May 29 22:30:33 2003 (5 months, 1 week ago)
Changed since 1.15: +3 -3 \[Select for Diff\]
Diffs to version 1.15 (long / unified)
Diffs ignoring whitespace to version 1.15 (long / unified)
1) Improve the SQL_C_VARBOOKMARK type handling.
2) Cleanup copy_and_convert_field() a little.
3) Set an error number and an error message for SQLAllocHandle(
SQL_HANDLE_DESC).

1.15 by hinoue
Tue May 27 22:26:37 2003 (5 months, 2 weeks ago)
Changed since 1.14: +3 -3 \[Select for Diff\]
Diffs to version 1.14 (long / unified)
Diffs ignoring whitespace to version 1.14 (long / unified)
Fix a bug about a bookmark handling in SQLBulkOperaitons(SQL_ADD,..)

1.14 by hinoue
Tue May 27 19:23:41 2003 (5 months, 2 weeks ago)
Changed since 1.13: +3 -3 \[Select for Diff\]
Diffs to version 1.13 (long / unified)
Diffs ignoring whitespace to version 1.13 (long / unified)
Remove date cast(::date) from the conversion of {d escape before
7.3 servers. 7.2 servers are poor in implicit cast from date -\>
timestamp without time zone.

1.13 by hinoue
Tue May 27 01:20:09 2003 (5 months, 2 weeks ago)
Changed since 1.12: +3 -3 \[Select for Diff\]
Diffs to version 1.12 (long / unified)
Diffs ignoring whitespace to version 1.12 (long / unified)
1) Correct the handling of bookmark in SQLBulkOperations.
2) Correct the calculation of a global index in SC_pos_add.
3) Cleanup global/rowset/resultset index handling a little.

1.12 by hinoue
Sun May 25 20:47:50 2003 (5 months, 2 weeks ago)
Changed since 1.11: +3 -3 \[Select for Diff\]
Diffs to version 1.11 (long / unified)
Diffs ignoring whitespace to version 1.11 (long / unified)
Correct a handling of offset in SQLBulkOperations.

1.11 by hinoue
Tue May 20 10:11:22 2003 (5 months, 3 weeks ago)
Changed since 1.10: +4 -4 \[Select for Diff\]
Diffs to version 1.10 (long / unified)
Diffs ignoring whitespace to version 1.10 (long / unified)
Fix a crash bug in SQLDriverConnect().

1.10 by hinoue
Tue May 20 06:39:28 2003 (5 months, 3 weeks ago)
Changed since 1.9: +3 -3 \[Select for Diff\]
Diffs to version 1.9 (long / unified)
Diffs ignoring whitespace to version 1.9 (long / unified)
The previous change wasn't in time of 7.3.0100.
It belongs to 7.03.0101.

1.9 by hinoue
Mon May 19 06:12:09 2003 (5 months, 3 weeks ago)
Changed since 1.8: +1 -1 \[Select for Diff\]
Diffs to version 1.8 (long / unified)
Diffs ignoring whitespace to version 1.8 (long / unified)
1) Revert a \*int8 as\* DSN option to \*numeric\* for MS Jet.
2) Add a SQL_CA2_SENSITIVITY_ADDTIONS mask to the reply for
SQLGetInfo(.., SQL_ATTR_KEYSET_DRIVEN_CURSOR_ATTRIBUTES2)
which would make a little OpenOffice happy.
3) Fix a bug in SQLGetInfo(.., SQL_ATTR_ROW_NUMBER) for keyset_driven
cursors.

1.8 by dpage
Thu May 15 04:24:40 2003 (5 months, 3 weeks ago)
CVS Tags: REL-07_03_0100
Changed since 1.7: +3 -3 \[Select for Diff\]
Diffs to version 1.7 (long / unified)
Diffs ignoring whitespace to version 1.7 (long / unified)
Updates for 07.03.0100

1.7 by dpage
Thu May 15 03:38:16 2003 (5 months, 3 weeks ago)
Changed since 1.6: +3 -3 \[Select for Diff\]
Diffs to version 1.6 (long / unified)
Diffs ignoring whitespace to version 1.6 (long / unified)
Updates for 07.03.0001

1.6 by hinoue
Mon May 12 11:44:08 2003 (5 months, 4 weeks ago)
Changed since 1.5: +3 -3 \[Select for Diff\]
Diffs to version 1.5 (long / unified)
Diffs ignoring whitespace to version 1.5 (long / unified)
1) Add a \*bytea as LO\* DSN option button.
2) Add japanese resources to psqlodbc.rc.
3) Add a dialog for the driver change.

1.5 by hinoue
Wed Apr 23 05:49:47 2003 (6 months, 2 weeks ago)
Changed since 1.4: +3 -3 \[Select for Diff\]
Diffs to version 1.4 (long / unified)
Diffs ignoring whitespace to version 1.4 (long / unified)
1) Avoid password leak in the log.
2) Reduce time() calls for the performance.
3) Improve the handling of per Driver resource.
4) #define HAVE_STRTOLL
etc.

1.4 by hinoue
Wed Nov 27 04:30:53 2002 (11 months, 1 week ago)
CVS Tags: REL-07_02_0005
Changed since 1.3: +3 -3 \[Select for Diff\]
Diffs to version 1.3 (long / unified)
Diffs ignoring whitespace to version 1.3 (long / unified)
Upgrade to 7.2.0005.

1.3 by hinoue
Thu Oct 10 02:37:54 2002 (13 months ago)
CVS Tags: REL-07_02_0004
Changed since 1.2: +3 -3 \[Select for Diff\]
Diffs to version 1.2 (long / unified)
Diffs ignoring whitespace to version 1.2 (long / unified)
1) Change SQLDescribeCol or SQLColAttribute to return right ResultNumCols for
keyset/static cursors.
2) Change PG_TYPE_TEXT -\> PG_TYPE_VARCHAR for character columns of the
result of catalog functions (bug report from Mike Mascari).

1.2 by hinoue
Mon Sep 23 04:08:22 2002 (13 months, 2 weeks ago)
CVS Tags: REL-07_02_0003
Changed since 1.1: +3 -3 \[Select for Diff\]
Diffs to version 1.1 (long / unified)
Diffs ignoring whitespace to version 1.1 (long / unified)
1) Removed most static variables for thread safety.
2) Trial implementation of the thread safe driver under
Windows.
3) Fix a bug about DSN options setting.
4) Fix a bug about Driver options setting.
5) Implement SQLProcedureColumns().
6) Changed default numeric precision/scale.
7) Fix some memory leaks in Unicode driver.
8) datetime -\> timestamp with time zone since 7.0.
9) Change manually started(using begin) transactions never
be implicitly committed.

1.1 by inoue
Thu May 9 00:10:22 2002 (18 months ago)
\[Select for Diff\]
Add a file for version control.

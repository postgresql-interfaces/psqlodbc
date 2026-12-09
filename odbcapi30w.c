/*-------
 * Module:			odbcapi30w.c
 *
 * Description:		This module contains UNICODE routines
 *
 * Classes:			n/a
 *
 * API functions:	SQLColAttributeW, SQLGetStmtAttrW, SQLSetStmtAttrW,
			SQLSetConnectAttrW, SQLGetConnectAttrW,
			SQLGetDescFieldW, SQLGetDescRecW, SQLGetDiagFieldW,
			SQLGetDiagRecW,
 *-------
 */

#include "psqlodbc.h"
#include "unicode_support.h"
#include <stdio.h>
#include <string.h>
#include <limits.h>

#include "pgapifunc.h"
#include "connection.h"
#include "statement.h"
#include "misc.h"


/*
 * SQLGetStmtAttrW
 *
 * Description:
 *      This function retrieves the current setting of a statement attribute.
 *      This is the Unicode (wide-character) version of SQLGetStmtAttr.
 *
 * Parameters:
 *      hstmt - Handle to the statement
 *      fAttribute - The attribute to retrieve (SQL_ATTR_* constant)
 *      rgbValue - Buffer to store the attribute value
 *      cbValueMax - Length of the rgbValue buffer in bytes
 *      pcbValue - Pointer to store the actual length of string data
 *
 * Returns:
 *      SQL_SUCCESS, SQL_SUCCESS_WITH_INFO, SQL_ERROR, or SQL_INVALID_HANDLE
 *
 * Comments:
 *      Unlike some other Unicode functions, this function doesn't need to perform
 *      character set conversion since statement attributes are not string-based
 *      or already handle Unicode conversion internally. It simply passes through
 *      to the core implementation function PGAPI_GetStmtAttr.
 */
RETCODE	SQL_API
SQLGetStmtAttrW(SQLHSTMT hstmt,
				SQLINTEGER	fAttribute,
				PTR		rgbValue,
				SQLINTEGER	cbValueMax,
				SQLINTEGER	*pcbValue)
{
	RETCODE	ret;
	StatementClass	*stmt = (StatementClass *) hstmt;

	MYLOG(0, "Entering\n");

	ENTER_STMT_CS((StatementClass *) hstmt);

	SC_clear_error((StatementClass *) hstmt);

	/* Set up savepoint for transaction safety */
	StartRollbackState(stmt);

	ret = PGAPI_GetStmtAttr(hstmt, fAttribute, rgbValue,
		cbValueMax, pcbValue);

	ret = DiscardStatementSvp(stmt, ret, FALSE);

	LEAVE_STMT_CS((StatementClass *) hstmt);

	return ret;
}

/*
 * SQLSetStmtAttrW
 *
 * Description:
 *      This function sets the current setting of a statement attribute.
 *      This is the Unicode (wide-character) version of SQLSetStmtAttr.
 *
 * Parameters:
 *      hstmt - Handle to the statement
 *      fAttribute - The attribute to set (SQL_ATTR_* constant)
 *      rgbValue - The value to set for the attribute
 *      cbValueMax - Length of the rgbValue buffer in bytes (for string data)
 *
 * Returns:
 *      SQL_SUCCESS, SQL_SUCCESS_WITH_INFO, SQL_ERROR, or SQL_INVALID_HANDLE
 *
 * Comments:
 *      Unlike some other Unicode functions, this function doesn't need to perform
 *      character set conversion since statement attributes are not string-based
 *      or already handle Unicode conversion internally. It simply passes through
 *      to the core implementation function PGAPI_SetStmtAttr.
 */
RETCODE SQL_API
SQLSetStmtAttrW(SQLHSTMT hstmt,
				SQLINTEGER	fAttribute,
				PTR		rgbValue,
				SQLINTEGER	cbValueMax)
{
	RETCODE	ret;
	StatementClass	*stmt = (StatementClass *) hstmt;

	MYLOG(0, "Entering\n");

	ENTER_STMT_CS(stmt);

	SC_clear_error(stmt);

	/* Set up savepoint for transaction safety */
	StartRollbackState(stmt);

	ret = PGAPI_SetStmtAttr(hstmt, fAttribute, rgbValue,
		cbValueMax);

	ret = DiscardStatementSvp(stmt, ret, FALSE);

	LEAVE_STMT_CS(stmt);

	return ret;
}

RETCODE SQL_API
SQLGetConnectAttrW(HDBC hdbc,
				   SQLINTEGER	fAttribute,
				   PTR		rgbValue,
				   SQLINTEGER	cbValueMax,
				   SQLINTEGER	*pcbValue)
{
	RETCODE	ret;

	MYLOG(0, "Entering\n");
	CC_examine_global_transaction((ConnectionClass *) hdbc);
	ENTER_CONN_CS((ConnectionClass *) hdbc);
	CC_clear_error((ConnectionClass *) hdbc);
	ret = PGAPI_GetConnectAttr(hdbc, fAttribute, rgbValue,
		cbValueMax, pcbValue);
	LEAVE_CONN_CS((ConnectionClass *) hdbc);
	return ret;
}

RETCODE SQL_API
SQLSetConnectAttrW(HDBC hdbc,
				   SQLINTEGER	fAttribute,
				   PTR		rgbValue,
				   SQLINTEGER	cbValue)
{
	RETCODE	ret;
	ConnectionClass *conn = (ConnectionClass *) hdbc;

	MYLOG(0, "Entering\n");
	CC_examine_global_transaction(conn);
	ENTER_CONN_CS(conn);
	CC_clear_error(conn);
	CC_set_in_unicode_driver(conn);
	ret = PGAPI_SetConnectAttr(hdbc, fAttribute, rgbValue,
		cbValue);
	LEAVE_CONN_CS(conn);
	return ret;
}

/*
 * SQLSetDescFieldW
 *
 * Description:
 *      This function sets the value of a field in a descriptor record.
 *      This is the Unicode (wide-character) version of SQLSetDescField.
 *
 * Parameters:
 *      DescriptorHandle - Handle to the descriptor
 *      RecNumber - The descriptor record number (1-based, 0 for header fields)
 *      FieldIdentifier - The field identifier (SQL_DESC_* constant)
 *      Value - The value to set for the field
 *      BufferLength - Length of the Value buffer in bytes (for string data)
 *
 * Returns:
 *      SQL_SUCCESS, SQL_SUCCESS_WITH_INFO, SQL_ERROR, or SQL_INVALID_HANDLE
 *
 * Comments:
 *      This function handles Unicode to UTF-8 conversion for string fields
 *      before calling the core implementation function PGAPI_SetDescField.
 */
RETCODE  SQL_API
SQLSetDescFieldW(SQLHDESC DescriptorHandle, SQLSMALLINT RecNumber,
				 SQLSMALLINT FieldIdentifier, PTR Value,
				 SQLINTEGER BufferLength)
{
	RETCODE	ret;
	SQLLEN	vallen;
    char    *uval = NULL;
	BOOL	val_alloced = FALSE;

	MYLOG(0, "Entering\n");

	/* Convert Unicode strings to UTF-8 for specific string fields */
	if (BufferLength > 0 || SQL_NTS == BufferLength)
	{
		switch (FieldIdentifier)
		{
			case SQL_DESC_BASE_COLUMN_NAME:
			case SQL_DESC_BASE_TABLE_NAME:
			case SQL_DESC_CATALOG_NAME:
			case SQL_DESC_LABEL:
			case SQL_DESC_LITERAL_PREFIX:
			case SQL_DESC_LITERAL_SUFFIX:
			case SQL_DESC_LOCAL_TYPE_NAME:
			case SQL_DESC_NAME:
			case SQL_DESC_SCHEMA_NAME:
			case SQL_DESC_TABLE_NAME:
			case SQL_DESC_TYPE_NAME:
				uval = ucs2_to_utf8(Value, BufferLength > 0 ? BufferLength / WCLEN : BufferLength, &vallen, FALSE);
				val_alloced = TRUE;
			break;
		}
	}

	/* For non-string fields or if conversion wasn't needed, use the original value */
	if (!val_alloced)
	{
		uval = Value;
		vallen = BufferLength;
	}

	DescLockHandle(DescriptorHandle, NULL);
	ret = PGAPI_SetDescField(DescriptorHandle, RecNumber, FieldIdentifier,
				uval, (SQLINTEGER) vallen);
	DescUnlockHandle(DescriptorHandle, NULL);

	/* Free the converted string if we allocated one */
	if (val_alloced)
		free(uval);

	return ret;
}

RETCODE SQL_API
SQLGetDescFieldW(SQLHDESC hdesc, SQLSMALLINT iRecord, SQLSMALLINT iField,
				 PTR rgbValue, SQLINTEGER cbValueMax,
				 SQLINTEGER *pcbValue)
{
	RETCODE	ret;
	SQLINTEGER		blen = 0, bMax,	*pcbV;
        char    *rgbV = NULL, *rgbVt;

	MYLOG(0, "Entering\n");
	switch (iField)
	{
		case SQL_DESC_BASE_COLUMN_NAME:
		case SQL_DESC_BASE_TABLE_NAME:
		case SQL_DESC_CATALOG_NAME:
		case SQL_DESC_LABEL:
		case SQL_DESC_LITERAL_PREFIX:
		case SQL_DESC_LITERAL_SUFFIX:
		case SQL_DESC_LOCAL_TYPE_NAME:
		case SQL_DESC_NAME:
		case SQL_DESC_SCHEMA_NAME:
		case SQL_DESC_TABLE_NAME:
		case SQL_DESC_TYPE_NAME:
			bMax = cbValueMax * 3 / WCLEN;
			rgbV = malloc(bMax + 1);
			pcbV = &blen;
			/* the truncation is recorded under the same lock as the read */
			DescLockHandle(hdesc, NULL);
			for (rgbVt = rgbV;; bMax = blen + 1, rgbVt = realloc(rgbV, bMax))
			{
				if (!rgbVt)
				{
					ret = SQL_ERROR;
					break;
				}
				rgbV = rgbVt;
				ret = PGAPI_GetDescField(hdesc, iRecord, iField, rgbV, bMax, pcbV);
				if (SQL_SUCCESS_WITH_INFO != ret || blen < bMax)
					break;
			}
			if (SQL_SUCCEEDED(ret))
			{
				blen = (SQLINTEGER) utf8_to_ucs2(rgbV, blen, (SQLWCHAR *) rgbValue, cbValueMax / WCLEN);
				/* in characters: an odd byte count holds whole ones only */
				if (SQL_SUCCESS == ret && blen >= cbValueMax / WCLEN)
				{
					ret = SQL_SUCCESS_WITH_INFO;
					DC_set_error(hdesc, STMT_TRUNCATED, "The buffer was too small for the rgbDesc.");
				}
				if (pcbValue)
					*pcbValue = blen * WCLEN;
			}
			DescUnlockHandle(hdesc, NULL);
			if (rgbV)
				free(rgbV);
			break;
		default:
			rgbV = rgbValue;
			bMax = cbValueMax;
			pcbV = pcbValue;
			DescLockHandle(hdesc, NULL);
			ret = PGAPI_GetDescField(hdesc, iRecord, iField, rgbV, bMax, pcbV);
			DescUnlockHandle(hdesc, NULL);
			break;
	}

	return ret;
}

/*
 * PGAPI_GetDiagRec() and PGAPI_GetDiagField() divide a long message text
 * into pieces by byte count (see ER_ReturnError()), so the piece returned
 * in a buffer of bufsize bytes may begin or end in the middle of a UTF-8
 * character, which utf8_to_ucs2_lf() rejects as a whole when errcheck is
 * TRUE.  Skip such partial characters at both ends of the piece: a
 * character that straddles two pieces is dropped, not the whole piece.
 */
static const char *
skip_partial_utf8(const char *str, SQLSMALLINT *len, SQLSMALLINT bufsize)
{
	const UCHAR *s = (const UCHAR *) str;
	SQLSMALLINT	n = *len, i, clen;
	BOOL		cut = FALSE;

	/* the buffer holds at most bufsize - 1 bytes and the terminator */
	if (n >= bufsize - 1)
	{
		n = bufsize - 1;
		cut = TRUE;		/* the end of the piece was cut by the byte count */
	}
	if (n < 0)
		n = 0;
	/* the rest of a character which began in the previous piece */
	for (i = 0; i < n && i < 3 && 0x80 == (s[i] & 0xc0); i++)
		;
	s += i;
	n -= i;
	/* a character which continues in the next piece */
	for (i = n - 1; cut && i >= 0 && i >= n - 3; i--)
	{
		if (0x80 == (s[i] & 0xc0))
			continue;
		if (0xf0 == (s[i] & 0xf8))
			clen = 4;
		else if (0xe0 == (s[i] & 0xf0))
			clen = 3;
		else if (0xc0 == (s[i] & 0xe0))
			clen = 2;
		else
			clen = 1;
		if (i + clen > n)
			n = i;
		break;
	}
	*len = n;
	return (const char *) s;
}

RETCODE SQL_API
SQLGetDiagRecW(SQLSMALLINT fHandleType,
			   SQLHANDLE	handle,
			   SQLSMALLINT	iRecord,
			   SQLWCHAR	*szSqlState,
			   SQLINTEGER	*pfNativeError,
			   SQLWCHAR	*szErrorMsg,
			   SQLSMALLINT	cbErrorMsgMax,
			   SQLSMALLINT	*pcbErrorMsg)
{
	RETCODE	ret;
        SQLSMALLINT	buflen, tlen;
        char    qstr_ansi[8], *mtxt = NULL;

	MYLOG(0, "Entering\n");
	buflen = 0;
	tlen = 0;
        if (szErrorMsg && cbErrorMsgMax > 0)
	{
                if (NULL == (mtxt = malloc(cbErrorMsgMax)))
			return SQL_ERROR;
		buflen = cbErrorMsgMax;
	}
	DiagLockHandle(fHandleType, handle);
	ret = PGAPI_GetDiagRec(fHandleType, handle, iRecord, (SQLCHAR *) qstr_ansi,
						   pfNativeError, (SQLCHAR *) mtxt, buflen, &tlen);
	DiagUnlockHandle(fHandleType, handle);
	if (SQL_SUCCEEDED(ret))
	{
		if (szSqlState)
			utf8_to_ucs2(qstr_ansi, -1, szSqlState, 6);
		if (mtxt)
		{
			SQLSMALLINT	wlen = tlen, reclen = tlen;
			const char *whole = skip_partial_utf8(mtxt, &wlen, buflen);
			SQLULEN ulen = utf8_to_ucs2_lf(whole, wlen, FALSE, szErrorMsg, cbErrorMsgMax, TRUE);
			if (ulen == (SQLULEN) -1)
				tlen = (SQLSMALLINT) locale_to_sqlwchar((SQLWCHAR *) szErrorMsg, mtxt, cbErrorMsgMax, FALSE);
			else
			{
				ucs2_terminate_output(szErrorMsg, cbErrorMsgMax, ulen);
				tlen = (SQLSMALLINT) ulen;
			}
			/*
			 * A record after the first has the size that an earlier
			 * request set, see ER_ReturnError(), and may not fit this
			 * buffer. The converted text is then the beginning of the
			 * record; report the length of the whole record, as
			 * SQLGetDiagRec() does.
			 */
			if (tlen >= 0 && reclen >= cbErrorMsgMax)
				tlen = reclen;
			if (tlen >= cbErrorMsgMax)
				ret = SQL_SUCCESS_WITH_INFO;
			else if (tlen < 0)
			{
				char errc[32];

				SPRINTF_FIXED(errc, "Error: SqlState=%s", qstr_ansi);
				tlen = utf8_to_ucs2(errc, -1, szErrorMsg, cbErrorMsgMax);
			}
		}
		if (pcbErrorMsg)
			*pcbErrorMsg = tlen;
	}
	if (mtxt)
		free(mtxt);
	return ret;
}

SQLRETURN SQL_API
SQLColAttributeW(SQLHSTMT	hstmt,
				 SQLUSMALLINT	iCol,
				 SQLUSMALLINT	iField,
				 SQLPOINTER	pCharAttr,
				 SQLSMALLINT	cbCharAttrMax,
				 SQLSMALLINT	*pcbCharAttr,
#if defined(_WIN64) || defined(SQLCOLATTRIBUTE_SQLLEN)
				 SQLLEN		*pNumAttr
#else
				 SQLPOINTER	pNumAttr
#endif
	)
{
	CSTR func = "SQLColAttributeW";
	RETCODE	ret;
	StatementClass	*stmt = (StatementClass *) hstmt;
	SQLSMALLINT	*rgbL, blen = 0, bMax;
        char    *rgbD = NULL, *rgbDt;

	MYLOG(0, "Entering\n");
	if (SC_connection_lost_check(stmt, __FUNCTION__))
		return SQL_ERROR;

	ENTER_STMT_CS(stmt);
	SC_clear_error(stmt);
	StartRollbackState(stmt);
	switch (iField)
	{
		case SQL_DESC_BASE_COLUMN_NAME:
		case SQL_DESC_BASE_TABLE_NAME:
		case SQL_DESC_CATALOG_NAME:
		case SQL_DESC_LABEL:
		case SQL_DESC_LITERAL_PREFIX:
		case SQL_DESC_LITERAL_SUFFIX:
		case SQL_DESC_LOCAL_TYPE_NAME:
		case SQL_DESC_NAME:
		case SQL_DESC_SCHEMA_NAME:
		case SQL_DESC_TABLE_NAME:
		case SQL_DESC_TYPE_NAME:
		case SQL_COLUMN_NAME:
			/*
			 * The buffer length and the returned length of
			 * PGAPI_ColAttributes are SQLSMALLINT, so the scratch buffer
			 * never holds more than SHRT_MAX bytes; a longer name from
			 * the server is truncated.
			 */
			if (cbCharAttrMax < 0)
			{
				SC_set_error(stmt, STMT_INVALID_BUFFER_LENGTH, "Invalid string or buffer length", func);
				ret = SQL_ERROR;
				break;
			}
			if (cbCharAttrMax < SHRT_MAX / 3)
				bMax = cbCharAttrMax * 3 / WCLEN;
			else
				bMax = SHRT_MAX;
			rgbD = malloc(bMax > 0 ? bMax : 1);
			rgbL = &blen;
			for (rgbDt = rgbD;; bMax = (blen < SHRT_MAX ? blen + 1 : SHRT_MAX), rgbDt = realloc(rgbD, bMax))
			{
				if (!rgbDt)
				{
					ret = SQL_ERROR;
					break;
				}
				rgbD = rgbDt;
				blen = 0;
				ret = PGAPI_ColAttributes(hstmt, iCol, iField, rgbD,
					bMax, rgbL, pNumAttr);
				if (SQL_SUCCESS_WITH_INFO != ret || (blen >= 0 && blen < bMax) || bMax >= SHRT_MAX)
					break;
			}
			if (SQL_SUCCEEDED(ret))
			{
				if (blen < 0 || blen >= bMax)
					blen = (bMax > 0) ? bMax - 1 : 0;
				blen = (SQLSMALLINT) utf8_to_ucs2(rgbD, blen, (SQLWCHAR *) pCharAttr, cbCharAttrMax / WCLEN);
				if (blen < 0)	/* not valid UTF-8 */
				{
					blen = 0;
					if (pCharAttr && cbCharAttrMax >= (SQLSMALLINT) WCLEN)
						*((SQLWCHAR *) pCharAttr) = 0;
				}
				/* the length is returned in bytes and must fit in a SQLSMALLINT */
				if (blen > SHRT_MAX / WCLEN)
					blen = SHRT_MAX / WCLEN;
				/* in characters: an odd byte count holds whole ones only */
				if (SQL_SUCCESS == ret && blen >= cbCharAttrMax / WCLEN)
				{
					ret = SQL_SUCCESS_WITH_INFO;
					SC_set_error(stmt, STMT_TRUNCATED, "The buffer was too small for the pCharAttr.", func);
				}
				if (pcbCharAttr)
					*pcbCharAttr = blen * WCLEN;
			}
			if (rgbD)
				free(rgbD);
			break;
		default:
			rgbD = pCharAttr;
			bMax = cbCharAttrMax;
			rgbL = pcbCharAttr;
			ret = PGAPI_ColAttributes(hstmt, iCol, iField, rgbD,
					bMax, rgbL, pNumAttr);
			break;
	}
	ret = DiscardStatementSvp(stmt, ret, FALSE);
	LEAVE_STMT_CS(stmt);

	return ret;
}

RETCODE SQL_API
SQLGetDiagFieldW(SQLSMALLINT	fHandleType,
				 SQLHANDLE		handle,
				 SQLSMALLINT	iRecord,
				 SQLSMALLINT	fDiagField,
				 SQLPOINTER		rgbDiagInfo,
				 SQLSMALLINT	cbDiagInfoMax,
				 SQLSMALLINT   *pcbDiagInfo)
{
	RETCODE		ret;
	SQLSMALLINT	*rgbL, blen = 0, bMax;
	char	   *rgbD = NULL, *rgbDt;

	MYLOG(0, "Entering Handle=(%u,%p) Rec=%d Id=%d info=(%p,%d)\n", fHandleType,
			handle, iRecord, fDiagField, rgbDiagInfo, cbDiagInfoMax);
	switch (fDiagField)
	{
		case SQL_DIAG_DYNAMIC_FUNCTION:
		case SQL_DIAG_CLASS_ORIGIN:
		case SQL_DIAG_CONNECTION_NAME:
		case SQL_DIAG_MESSAGE_TEXT:
		case SQL_DIAG_SERVER_NAME:
		case SQL_DIAG_SQLSTATE:
		case SQL_DIAG_SUBCLASS_ORIGIN:
			if (cbDiagInfoMax < 0)
				return SQL_ERROR;
			/*
			 * The length of a record is returned in bytes in a
			 * SQLSMALLINT, so keep the record that ER_ReturnError
			 * adopts from this request small enough for blen * WCLEN
			 * to fit; this also keeps bMax from wrapping. The rest of a
			 * longer message comes back as the following records.
			 */
			if (cbDiagInfoMax < SHRT_MAX / 3)
				bMax = cbDiagInfoMax * 3 / WCLEN + 1;
			else
				bMax = SHRT_MAX / WCLEN;
			if (rgbD = malloc(bMax), !rgbD)
				return SQL_ERROR;
			rgbL = &blen;
			for (rgbDt = rgbD;; bMax = (blen < SHRT_MAX ? blen + 1 : SHRT_MAX), rgbDt = realloc(rgbD, bMax))
			{
				if (!rgbDt)
				{
					free(rgbD);
					return SQL_ERROR;
				}
				rgbD = rgbDt;
				blen = 0;
				DiagLockHandle(fHandleType, handle);
				ret = PGAPI_GetDiagField(fHandleType, handle, iRecord, fDiagField, rgbD,
					bMax, rgbL);
				DiagUnlockHandle(fHandleType, handle);
				if (SQL_SUCCESS_WITH_INFO != ret || (blen >= 0 && blen < bMax) || bMax >= SHRT_MAX)
					break;
			}
			if (SQL_SUCCEEDED(ret))
			{
				SQLULEN		ulen;
				SQLSMALLINT	wlen;
				const char *whole;

				if (blen < 0 || blen >= bMax)
					blen = bMax - 1;
				wlen = blen;
				whole = skip_partial_utf8(rgbD, &wlen, bMax);
				ulen = utf8_to_ucs2_lf(whole, wlen, FALSE, (SQLWCHAR *) rgbDiagInfo, cbDiagInfoMax / WCLEN, TRUE);
				if (ulen == (SQLULEN) -1)
					blen = (SQLSMALLINT) locale_to_sqlwchar((SQLWCHAR *) rgbDiagInfo, rgbD, cbDiagInfoMax / WCLEN, FALSE);
				else
				{
					ucs2_terminate_output((SQLWCHAR *) rgbDiagInfo, cbDiagInfoMax / WCLEN, ulen);
					blen = (SQLSMALLINT) (ulen > SHRT_MAX ? SHRT_MAX : ulen);
				}
				if (blen < 0)	/* neither UTF-8 nor the locale encoding */
				{
					blen = 0;
					if (rgbDiagInfo && cbDiagInfoMax >= (SQLSMALLINT) WCLEN)
						*((SQLWCHAR *) rgbDiagInfo) = 0;
				}
				/* the length is returned in bytes and must fit in a SQLSMALLINT */
				if (blen > SHRT_MAX / WCLEN)
					blen = SHRT_MAX / WCLEN;
				/* in characters: an odd byte count holds whole ones only */
				if (SQL_SUCCESS == ret && blen >= cbDiagInfoMax / WCLEN)
					ret = SQL_SUCCESS_WITH_INFO;
				if (pcbDiagInfo)
				{
					*pcbDiagInfo = blen * WCLEN;
				}
			}
			if (rgbD)
				free(rgbD);
			break;
		default:
			rgbD = rgbDiagInfo;
			bMax = cbDiagInfoMax;
			rgbL = pcbDiagInfo;
			DiagLockHandle(fHandleType, handle);
			ret = PGAPI_GetDiagField(fHandleType, handle, iRecord, fDiagField, rgbD,
				bMax, rgbL);
			DiagUnlockHandle(fHandleType, handle);
			break;
	}

	return ret;
}

/*
 * SQLGetDescRecW
 *
 * Description:
 *      This function retrieves the current settings or values of fields in a descriptor record.
 *      It's the wide-character (Unicode) version of SQLGetDescRec.
 *
 * Parameters:
 *      DescriptorHandle - Handle to the descriptor
 *      RecNumber - The descriptor record number (1-based)
 *      Name - Buffer to store the descriptor name (Unicode)
 *      BufferLength - Length of the Name buffer in characters
 *      StringLength - Pointer to store the actual length of the name
 *      Type - Pointer to store the SQL data type
 *      SubType - Pointer to store the data type subcode
 *      Length - Pointer to store the data length
 *      Precision - Pointer to store the numeric precision
 *      Scale - Pointer to store the numeric scale
 *      Nullable - Pointer to store the nullability attribute
 *
 * Returns:
 *      SQL_SUCCESS, SQL_SUCCESS_WITH_INFO, SQL_ERROR, or SQL_INVALID_HANDLE
 */
RETCODE		SQL_API
SQLGetDescRecW(SQLHDESC DescriptorHandle,
			  SQLSMALLINT RecNumber, SQLWCHAR *Name,
			  SQLSMALLINT BufferLength, SQLSMALLINT *StringLength,
			  SQLSMALLINT *Type, SQLSMALLINT *SubType,
			  SQLLEN *Length, SQLSMALLINT *Precision,
			  SQLSMALLINT *Scale, SQLSMALLINT *Nullable)
{
	RETCODE		ret;
	char		*NameA = NULL;  /* Temporary buffer for the UTF-8 version of name */
	SQLSMALLINT	nlen = 0;      /* Length of the name string */
	SQLSMALLINT	buflen = 0;    /* Size of NameA in bytes */

	MYLOG(0, "Entering h=%p rec=%d name=%p blen=%d\n", DescriptorHandle, RecNumber, Name, BufferLength);
	MYLOG(0, "str=%p type=%p sub=%p len=%p prec=%p scale=%p null=%p\n", StringLength, Type, SubType, Length, Precision, Scale, Nullable);

	/*
	 * Allocate a temporary buffer for the UTF-8 version of the name. A
	 * UCS-2 character takes up to 3 bytes in UTF-8.
	 */
	if (Name && BufferLength > 0)
	{
		buflen = (BufferLength < SHRT_MAX / 3) ? BufferLength * 3 : SHRT_MAX;
		if (NULL == (NameA = malloc(buflen)))
		{
			DescLockHandle(DescriptorHandle, NULL);
			DC_set_error((DescriptorClass *) DescriptorHandle, DESC_NO_MEMORY_ERROR, "Could not allocate memory for the name");
			DescUnlockHandle(DescriptorHandle, NULL);
			return SQL_ERROR;
		}
		NameA[0] = '\0';
	}

	/* Call the core implementation with UTF-8 parameters */
	DescLockHandle(DescriptorHandle, NULL);
	ret = PGAPI_GetDescRec(DescriptorHandle, RecNumber, (SQLCHAR *) NameA, buflen,
			&nlen, Type, SubType, Length, Precision,
			Scale, Nullable);

	if (SQL_SUCCEEDED(ret))
	{
		/* Convert the name to Unicode; NameA holds at most buflen - 1 bytes */
		if (NameA)
		{
			SQLULEN	ulen;

			if (nlen < 0 || nlen >= buflen)
				nlen = (SQLSMALLINT) strlen(NameA);

			/* Try UTF-8 to UCS-2 conversion first */
			ulen = utf8_to_ucs2_lf(NameA, nlen, FALSE, Name, BufferLength, TRUE);

			if (ulen == (SQLULEN) -1)
				/* Fall back to locale-based conversion if UTF-8 conversion fails */
				nlen = (SQLSMALLINT) locale_to_sqlwchar((SQLWCHAR *) Name, NameA, BufferLength, FALSE);
			else
			{
				ucs2_terminate_output(Name, BufferLength, ulen);
				nlen = (SQLSMALLINT) ulen;
			}
			if (nlen < 0)	/* neither UTF-8 nor the locale encoding */
			{
				nlen = 0;
				Name[0] = 0;
			}

			/* If the name was truncated, return success with info */
			if (nlen >= BufferLength)
				ret = SQL_SUCCESS_WITH_INFO;
		}

		else if (StringLength && nlen > 0)
		{
			/*
			 * No buffer was given, so the call converted no character
			 * and nlen is still the name's length in UTF-8 bytes. The
			 * caller asking
			 * how long the name is must be told in characters, as the
			 * call with a buffer reports, or it sizes that buffer in the
			 * wrong unit. Fetch the name into a buffer of our own to
			 * count them.
			 */
			char	*cntbuf = malloc((size_t) nlen + 1);

			if (cntbuf)
			{
				SQLSMALLINT	cntlen = 0;

				if (SQL_SUCCEEDED(PGAPI_GetDescRec(DescriptorHandle,
								RecNumber, (SQLCHAR *) cntbuf,
								(SQLSMALLINT) (nlen + 1), &cntlen,
								NULL, NULL, NULL, NULL, NULL, NULL)))
				{
					SQLULEN	ulen = utf8_to_ucs2_lf(cntbuf, cntlen, FALSE,
												   NULL, 0, TRUE);

					if (ulen != (SQLULEN) -1)
						nlen = (SQLSMALLINT) ulen;
				}
				free(cntbuf);
			}
		}

		/* Return the actual string length if the caller wants it */
		if (StringLength)
			*StringLength = nlen;
	}
	/*
	 * Held until here: the character-counting call above reaches the
	 * statement that owns an IRD, which is what this lock protects from a
	 * concurrent SQLFreeStmt.
	 */
	DescUnlockHandle(DescriptorHandle, NULL);

	/* Clean up the temporary buffer */
	if (NameA)
		free(NameA);

	return ret;
}

/*
 * SQLSetDescRecW
 *
 * Description:
 *      This function sets multiple descriptor fields with a single call.
 *      This is the Unicode (wide-character) version of SQLSetDescRec.
 *
 * Parameters:
 *      DescriptorHandle - Handle to the descriptor
 *      RecNumber - The descriptor record number (1-based)
 *      Type - SQL data type
 *      SubType - Datetime or interval subcode
 *      Length - Maximum data length
 *      Precision - Precision of numeric types
 *      Scale - Scale of numeric types
 *      Data - Pointer to data buffer (Unicode)
 *      StringLength - Pointer to buffer length
 *      Indicator - Pointer to indicator variable
 *
 * Returns:
 *      SQL_SUCCESS, SQL_SUCCESS_WITH_INFO, SQL_ERROR, or SQL_INVALID_HANDLE
 *
 * Comments:
 *      This function handles Unicode to UTF-8 conversion for string data
 *      before calling the core implementation function PGAPI_SetDescRec.
 */
RETCODE		SQL_API
SQLSetDescRecW(SQLHDESC DescriptorHandle,
			  SQLSMALLINT RecNumber, SQLSMALLINT Type,
			  SQLSMALLINT SubType, SQLLEN Length,
			  SQLSMALLINT Precision, SQLSMALLINT Scale,
			  PTR Data, SQLLEN *StringLength,
			  SQLLEN *Indicator)
{
	RETCODE		ret;

	MYLOG(0, "Entering h=%p rec=%d type=%d sub=%d len=" FORMAT_LEN " prec=%d scale=%d data=%p\n", DescriptorHandle, RecNumber, Type, SubType, Length, Precision, Scale, Data);
	MYLOG(0, "str=%p ind=%p\n", StringLength, Indicator);

	/*
	 * Data is a deferred pointer to a bound buffer owned by the application;
	 * PGAPI_SetDescRec stores it (and StringLength) to be dereferenced later
	 * at fetch or execute time. The previous code converted Data into a
	 * freshly malloc'd buffer and freed it before returning, and passed the
	 * address of a local for the length, so the stored pointers dangled.
	 * Pass the application's pointers through unchanged, as the ANSI entry
	 * point does; the bound buffer's encoding is interpreted by its C type
	 * at use time, not re-encoded here.
	 */
	DescLockHandle(DescriptorHandle, NULL);
	ret = PGAPI_SetDescRec(DescriptorHandle, RecNumber, Type,
			SubType, Length, Precision, Scale, Data,
			StringLength, Indicator);
	DescUnlockHandle(DescriptorHandle, NULL);

	return ret;
}

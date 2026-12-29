/* mlang.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define MAX_MIMECP_NAME 64
#define MAX_MIMECSET_NAME 50
#define MAX_MIMEFACE_NAME 32
#define MAX_RFC1766_NAME 6
#define MAX_LOCALE_NAME 32
#define MAX_SCRIPT_NAME 48
#define CPIOD_PEEK 0x40000000L
#define CPIOD_FORCE_PROMPT 0x80000000L
typedef struct tagMIMECPINFO { DWORD dwFlags; UINT uiCodePage; UINT uiFamilyCodePage; WCHAR wszDescription[MAX_MIMECP_NAME]; WCHAR wszWebCharset[MAX_MIMECSET_NAME]; WCHAR wszHeaderCharset[MAX_MIMECSET_NAME]; WCHAR wszBodyCharset[MAX_MIMECSET_NAME]; WCHAR wszFixedWidthFont[MAX_MIMEFACE_NAME]; WCHAR wszProportionalFont[MAX_MIMEFACE_NAME]; BYTE bGDICharset; } MIMECPINFO;
typedef MIMECPINFO *PMIMECPINFO;
typedef struct tagMIMECSETINFO { UINT uiCodePage; UINT uiInternetEncoding; WCHAR wszCharset[MAX_MIMECSET_NAME]; } MIMECSETINFO;
typedef MIMECSETINFO *PMIMECSETINFO;
typedef struct tagRFC1766INFO { LCID lcid; WCHAR wszRfc1766[MAX_RFC1766_NAME]; WCHAR wszLocaleName[MAX_LOCALE_NAME]; } RFC1766INFO;
typedef RFC1766INFO *PRFC1766INFO;
typedef struct tagSCRIPTINFO { SCRIPT_ID ScriptId; UINT uiCodePage; WCHAR wszDescription[MAX_SCRIPT_NAME]; WCHAR wszFixedWidthFont[MAX_MIMEFACE_NAME]; WCHAR wszProportionalFont[MAX_MIMEFACE_NAME]; } SCRIPTINFO;
typedef SCRIPTINFO *PSCRIPTINFO;
typedef struct tagDetectEncodingInfo { UINT nLangID; UINT nCodePage; INT nDocPercent; INT nConfidence; } DetectEncodingInfo;
typedef DetectEncodingInfo *pDetectEncodingInfo;
typedef struct tagSCRIPTFONTINFO { SCRIPT_IDS scripts; WCHAR wszFont[MAX_MIMEFACE_NAME]; } SCRIPTFONTINFO;
typedef SCRIPTFONTINFO *PSCRIPTFONTINFO;
typedef struct tagUNICODERANGE { WCHAR wcFrom; WCHAR wcTo; } UNICODERANGE;
typedef IEnumCodePage *LPENUMCODEPAGE;
typedef IEnumRfc1766 *LPENUMRFC1766;
typedef IEnumScript *LPENUMScript;
typedef IMLangConvertCharset *LPMLANGCONVERTCHARSET;
typedef IMultiLanguage *LPMULTILANGUAGE;
typedef IMultiLanguage2 *LPMULTILANGUAGE2;
typedef IMLangCodePages *LPMLANGCODEPAGES;
typedef IMLangFontLink *LPMLANGFONTLINK;
typedef IMLangFontLink2 *LPMLANGFONTLINK2;
typedef IMultiLanguage3 *LPMULTILANGUAGE3;

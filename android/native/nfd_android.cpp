// No file dialogs in the game itself: the first screen (Start.java) takes the ROMs before it starts.
#include "nfd.h"
extern "C" {
nfdresult_t NFD_Init(void) { return NFD_OKAY; }
void NFD_Quit(void) {}
void NFD_FreePathN(nfdnchar_t*) {}
nfdresult_t NFD_OpenDialogN(nfdnchar_t**, const nfdnfilteritem_t*, nfdfiltersize_t, const nfdnchar_t*) { return NFD_CANCEL; }
nfdresult_t NFD_OpenDialogMultipleN(const nfdpathset_t**, const nfdnfilteritem_t*, nfdfiltersize_t, const nfdnchar_t*) { return NFD_CANCEL; }
nfdresult_t NFD_SaveDialogN(nfdnchar_t**, const nfdnfilteritem_t*, nfdfiltersize_t, const nfdnchar_t*, const nfdnchar_t*) { return NFD_CANCEL; }
nfdresult_t NFD_PickFolderN(nfdnchar_t**, const nfdnchar_t*) { return NFD_CANCEL; }
nfdresult_t NFD_PathSet_GetCount(const nfdpathset_t*, nfdpathsetsize_t* n) { *n = 0; return NFD_OKAY; }
nfdresult_t NFD_PathSet_GetPathN(const nfdpathset_t*, nfdpathsetsize_t, nfdnchar_t**) { return NFD_ERROR; }
void NFD_PathSet_FreePathN(const nfdnchar_t*) {}
void NFD_PathSet_Free(const nfdpathset_t*) {}
const char* NFD_GetError(void) { return ""; }
void NFD_ClearError(void) {}
}

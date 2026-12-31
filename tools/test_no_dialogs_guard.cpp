// Must fail without a dialog (no_dialogs.cpp). CTest expects the failure (WILL_FAIL); a dialog would time out.
#include <cassert>
int main() { assert(!"expected failure"); return 0; }
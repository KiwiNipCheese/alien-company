#pragma once
namespace aimp {
// Which file the engine's reader is finishing, for the crash record. AI.exe+5AB9D0 ("request done") says that it is finished (5ABA9A) and then uses its object once
// more (5ABAA0): the file's owner may have destroyed it in between, and the memory may already be another file's. So the name is taken
// before, while the owner still waits. Nothing is changed for the game.
void FileReaderNoteInstall();
const char* FileReaderNoteCrash();      // twin-crash:file: as if it died there, with the last file it finished
}

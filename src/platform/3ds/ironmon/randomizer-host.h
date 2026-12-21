/* ironmon-3ds: runs the native randomizer port the way the tracker runs "java -jar PokeRandoZX.jar cli ...".
 * Blocking, like os.execute + java on BizHawk (the game pauses meanwhile); the work runs on its own thread for the
 * stack (and the extra core on a New 3DS). Copyright (C) ironmon-3ds. MPL-2.0. */
#ifndef IRONMON_RANDOMIZER_HOST_H
#define IRONMON_RANDOMIZER_HOST_H

#include <stdint.h>

// args: what follows "cli" on the java command line. *out / *err: malloc'd stdout / stderr text (caller frees).
// Returns the CLI exit code (0 = "Randomized successfully!"). *seed and *ms describe the run (for the log).
// phaseMs (optional, 4 entries): read the Source ROM, load it (detect + parse), randomize, write ROM + log.
// Breakdown of the last job's write phase, for the log.
const char* ironmonRandomizeWriteDetail(void);

int ironmonRandomize(int argc, const char* const* argv, char** out, char** err, int64_t* seed, uint32_t* ms,
                     uint32_t* phaseMs);

#endif

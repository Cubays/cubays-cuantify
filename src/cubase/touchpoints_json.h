// cubase.json of Cuantify, written from the touchpoint table (touchpoints.cpp). Not part of the mod's dll: the self-test and
// the cuantify-cubase-json tool link it. The table stays the one source; cubase.json beside mod.json is its MODS.md
// "Merge-ready internals" form, and the self-test fails when the two differ.
#pragma once

#include <string>

namespace cuantify::cubase::tp {

// The whole file, LF line endings, one entry per line, in table order. Throws std::runtime_error when the table is
// inconsistent (one name with two different values), which would make the file lie.
// `coreMapPath`: the core's symbols.cpp, from which a symbol's kind is taken when the core map has the name; null = no core
// source at hand (the published mod repository), the kind is guessed from the signature for every symbol.
std::string touchpointsJson(const char* coreMapPath = nullptr);

// Compares the file at `path` with touchpointsJson() (line endings ignored). Empty = they agree; else why not.
// Without a core map the "kind" of the symbols is not compared (it would be a guess on one side).
std::string compareCubaseJson(const char* path, const char* coreMapPath = nullptr);

// Writes touchpointsJson() to `path` (LF). False when the file cannot be written.
bool writeCubaseJson(const char* path, const char* coreMapPath = nullptr);

} // namespace cuantify::cubase::tp

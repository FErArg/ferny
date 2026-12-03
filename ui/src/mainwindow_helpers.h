#pragma once

#include <Scintilla.h>  // uptr_t

#include <cstdint>

class QByteArray;
class QString;

namespace ferny {

class FernyEditor;
enum class EolMode : std::int32_t;

// Indicators: 8-10 diagnostics, 11 marked occurrences (FernyEditor),
// 12 misspelled words (H4.2c), 13 find bar matches.
constexpr uptr_t kSpellIndicator = 12;
constexpr uptr_t kSearchIndicator = 13;

// Human-readable name of an end-of-line mode.
QString eolName(EolMode mode);

// Replaces the whole text as one undoable change, keeping the cursor.
void replaceWholeText(FernyEditor *editor, const QByteArray &text);

}  // namespace ferny

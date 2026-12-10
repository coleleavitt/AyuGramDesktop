// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2025
#pragma once

#include "base/assertion.h"
#include "ui/text/text_entity.h"

#include <vector>

namespace Ayu::Translator {

[[nodiscard]] bool IsCompleteTranslationResult(
	const std::vector<TextWithEntities> &translated,
	int expected);

} // namespace Ayu::Translator

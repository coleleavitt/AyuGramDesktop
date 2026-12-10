// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2025
#include "ayu/features/translator/translation_result_validation.h"

#include <algorithm>

namespace Ayu::Translator {

bool IsCompleteTranslationResult(
		const std::vector<TextWithEntities> &translated,
		int expected) {
	return (expected > 0)
		&& (translated.size() == static_cast<size_t>(expected))
		&& !std::any_of(
			translated.begin(),
			translated.end(),
			[](const TextWithEntities &item) {
				return item.empty();
			});
}

} // namespace Ayu::Translator

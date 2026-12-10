/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ayu/features/translator/translation_result_validation.h"

#include <iostream>
#include <utility>

namespace {

[[nodiscard]] TextWithEntities Text(QString text) {
	return TextWithEntities{ .text = std::move(text) };
}

bool Check(bool condition, const char *name) {
	if (!condition) {
		std::cerr << "failed: " << name << '\n';
	}
	return condition;
}

} // namespace

int main() {
	using Ayu::Translator::IsCompleteTranslationResult;

	auto passed = true;
	passed &= Check(
		IsCompleteTranslationResult(
			{ Text(QStringLiteral("one")), Text(QStringLiteral("two")) },
			2),
		"accepts complete non-empty batch");
	passed &= Check(
		!IsCompleteTranslationResult({ Text(QStringLiteral("one")) }, 2),
		"rejects short batch");
	passed &= Check(
		!IsCompleteTranslationResult(
			{ Text(QStringLiteral("one")), Text(QString()) },
			2),
		"rejects empty item");
	passed &= Check(
		!IsCompleteTranslationResult({}, 0),
		"rejects zero expected count");

	return passed ? 0 : 1;
}

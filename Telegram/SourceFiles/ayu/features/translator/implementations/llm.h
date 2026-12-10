// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base.h"

#include <QtNetwork/QNetworkAccessManager>

namespace Ayu::Translator {

// Translates a batch with an LLM through an Anthropic Messages endpoint
// (llmTranslatorUrl), sending the chat's preceding messages as context so
// dropped subjects, idioms and names come out right.
class LlmTranslator final : public BaseTranslator
{
	Q_OBJECT

public:
	static LlmTranslator &instance();

	[[nodiscard]] CallbackCancel startTranslation(
		const StartTranslationArgs &args
	) override;

private:
	explicit LlmTranslator(QObject *parent = nullptr);

	QNetworkAccessManager _nam;
};

}

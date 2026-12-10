// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2025
#pragma once

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtCore/QString>

#include "./base.h"

namespace Ayu::Translator {

// Uses the endpoint of DeepL's iOS app (oneshot-free), which takes a whole
// batch in one request. The old www2 jsonrpc endpoint now answers every
// request with an "update the app" notice instead of a translation.
class DeepLTranslator final : public BaseTranslator
{
	Q_OBJECT

public:
	static DeepLTranslator &instance();

	[[nodiscard]] QSet<QString> supportedLanguages() const override;

	[[nodiscard]] CallbackCancel startTranslation(
		const StartTranslationArgs &args
	) override;

private:
	explicit DeepLTranslator(QObject *parent = nullptr);

	QNetworkAccessManager _nam;
	QString _instanceId;
	QString _sessionId;
};

}

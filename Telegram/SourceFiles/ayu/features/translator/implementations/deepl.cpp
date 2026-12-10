// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2025
#include "deepl.h"

#include <memory>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtNetwork/QNetworkRequest>
#include <QtNetwork/QNetworkReply>
#include <QtCore/QUrl>
#include <QtCore/QUuid>

#include "ayu/features/translator/html_parser.h"

namespace Ayu::Translator {

namespace {

constexpr auto kDeepLUrl = "https://oneshot-free.www.deepl.com/v1/translate";
constexpr auto kAppVersion = "26.61";
constexpr auto kAppBuild = "3162689832";
constexpr auto kTimeoutMs = 20000;

QString mapToDeepLTarget(const QString &lang) {
	const auto code = lang.trimmed().toLower();
	if (code == u"en"_q) {
		return u"EN-US"_q;
	} else if (code == u"pt"_q) {
		return u"PT-BR"_q;
	} else if (code == u"zh"_q || code == u"zh-hans"_q || code == u"zh-cn"_q) {
		return u"ZH-HANS"_q;
	} else if (code == u"zh-hant"_q || code == u"zh-tw"_q) {
		return u"ZH-HANT"_q;
	} else if (code == u"no"_q) {
		return u"NB"_q;
	}
	return code.section('-', 0, 0).toUpper();
}

} // namespace

DeepLTranslator &DeepLTranslator::instance() {
	static DeepLTranslator inst;
	return inst;
}

DeepLTranslator::DeepLTranslator(QObject *parent)
	: BaseTranslator(parent)
	, _instanceId(QUuid::createUuid().toString(QUuid::WithoutBraces))
	, _sessionId(QUuid::createUuid().toString(QUuid::WithoutBraces)) {
}

QSet<QString> DeepLTranslator::supportedLanguages() const {
	static const QSet<QString> languages = {
		QStringLiteral("bg"), QStringLiteral("cs"), QStringLiteral("da"), QStringLiteral("de"),
		QStringLiteral("el"), QStringLiteral("en"), QStringLiteral("es"), QStringLiteral("et"),
		QStringLiteral("fi"), QStringLiteral("fr"), QStringLiteral("hu"), QStringLiteral("id"),
		QStringLiteral("it"), QStringLiteral("ja"), QStringLiteral("ko"), QStringLiteral("lt"),
		QStringLiteral("lv"), QStringLiteral("nb"), QStringLiteral("nl"), QStringLiteral("pl"),
		QStringLiteral("pt"), QStringLiteral("ro"), QStringLiteral("ru"), QStringLiteral("sk"),
		QStringLiteral("sl"), QStringLiteral("sv"), QStringLiteral("tr"), QStringLiteral("uk"),
		QStringLiteral("zh")
	};
	return languages;
}

CallbackCancel DeepLTranslator::startTranslation(
	const StartTranslationArgs &args
) {
	const auto &texts = args.parsedData.texts;
	const auto onSuccess = args.onSuccess;
	const auto onFail = args.onFail;
	if (texts.empty() || args.parsedData.toLang.trimmed().isEmpty()) {
		if (onFail) onFail(false);
		return [] {};
	}
	const auto target = mapToDeepLTarget(args.parsedData.toLang);
	if (!supportedLanguages().contains(target.left(2).toLower())) {
		if (onFail) onFail(false);
		return [] {};
	}

	auto list = QJsonArray();
	for (const auto &text : texts) {
		list.append(text.text);
	}
	auto body = QJsonObject();
	body.insert(u"text"_q, list);
	body.insert(u"target_lang"_q, target);

	QNetworkRequest req(QUrl(QString::fromLatin1(kDeepLUrl)));
	req.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_q);
	req.setHeader(
		QNetworkRequest::UserAgentHeader,
		u"DeepL iOS %1 (%2)"_q.arg(QString::fromLatin1(kAppVersion), QString::fromLatin1(kAppBuild)));
	req.setRawHeader("Accept", "application/json");
	req.setRawHeader("x-app-os-name", "iOS");
	req.setRawHeader("x-app-os-version", "26.1");
	req.setRawHeader("x-app-version", kAppVersion);
	req.setRawHeader("x-app-build", kAppBuild);
	req.setRawHeader("x-app-device", "iPhone17,1");
	req.setRawHeader("x-app-instance-id", _instanceId.toLatin1());
	req.setRawHeader("x-app-session-id", _sessionId.toLatin1());
	req.setTransferTimeout(kTimeoutMs);

	const auto expected = int(texts.size());
	QPointer<QNetworkReply> reply = _nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
	QObject::connect(reply, &QNetworkReply::finished, reply, [reply, onSuccess, onFail, expected] {
		if (!reply) return;
		reply->deleteLater();
		const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		if (reply->error() != QNetworkReply::NoError) {
			// 429 and network errors are worth a later retry; the caller moves
			// on to the next provider meanwhile.
			if (onFail) onFail(status == 429 || status == 0 || status >= 500);
			return;
		}
		const auto doc = QJsonDocument::fromJson(reply->readAll());
		const auto translations = doc.object().value(u"translations"_q).toArray();
		if (translations.size() != expected) {
			if (onFail) onFail(false);
			return;
		}
		auto result = std::vector<TextWithEntities>();
		result.reserve(expected);
		for (const auto &value : translations) {
			const auto text = value.toObject().value(u"text"_q).toString();
			result.push_back(shouldWrapInHtml()
				? Html::htmlToEntities(text)
				: TextWithEntities{ text });
		}
		if (onSuccess) onSuccess(result);
	});

	return [reply] {
		if (reply && reply->isRunning()) {
			reply->abort();
		}
	};
}

}

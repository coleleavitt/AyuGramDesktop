// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2025
#include "reverso.h"

#include <memory>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include "ayu/features/translator/html_parser.h"

namespace Ayu::Translator {

namespace {

constexpr auto kReversoUrl = "https://api.reverso.net/translate/v1/translation";

QString mapToReversoLang(QString lang) {
	auto normalized = lang.trimmed().toLower();
	if (normalized.isEmpty() || normalized == QStringLiteral("auto")) {
		return QStringLiteral("auto");
	}
	if (normalized == QStringLiteral("nb")) {
		return QStringLiteral("no");
	}
	if (normalized == QStringLiteral("zh-hans")
		|| normalized == QStringLiteral("zh-cn")
		|| normalized == QStringLiteral("zh-hant")
		|| normalized == QStringLiteral("zh-tw")) {
		return QStringLiteral("zh");
	}
	if (normalized.contains('-')) {
		normalized = normalized.section('-', 0, 0);
	}
	return normalized;
}

QString extractTranslation(const QJsonObject &root) {
	const auto value = root.value(QStringLiteral("translation"));
	if (value.isArray()) {
		auto result = QString();
		const auto items = value.toArray();
		for (const auto &item : items) {
			result += item.toString();
		}
		return result;
	}
	return value.toString();
}

} // namespace

ReversoTranslator &ReversoTranslator::instance() {
	static ReversoTranslator inst;
	return inst;
}

ReversoTranslator::ReversoTranslator(QObject *parent)
	: MultiThreadTranslator(parent) {
}

QSet<QString> ReversoTranslator::supportedLanguages() const {
	static const QSet<QString> languages = {
		QStringLiteral("ar"), QStringLiteral("de"), QStringLiteral("en"), QStringLiteral("es"),
		QStringLiteral("fr"), QStringLiteral("he"), QStringLiteral("it"), QStringLiteral("ja"),
		QStringLiteral("ko"), QStringLiteral("nl"), QStringLiteral("pl"), QStringLiteral("pt"),
		QStringLiteral("ro"), QStringLiteral("ru"), QStringLiteral("tr"), QStringLiteral("uk"),
		QStringLiteral("zh")
	};
	return languages;
}

QPointer<QNetworkReply> ReversoTranslator::startSingleTranslation(
	const MultiThreadArgs &args
) {
	const auto &text = args.parsedData.text;
	const auto &fromLang = args.parsedData.fromLang;
	const auto &toLang = args.parsedData.toLang;
	const auto onSuccess = args.onSuccess;
	const auto onFail = args.onFail;

	if (text.empty() || toLang.isEmpty()) {
		if (onFail) onFail(false);
		return nullptr;
	}

	const auto from = mapToReversoLang(fromLang);
	const auto to = mapToReversoLang(toLang);
	const auto textToTranslate = shouldWrapInHtml() ? Html::entitiesToHtml(text) : text.text;

	QJsonObject options;
	options.insert(QStringLiteral("contextResults"), true);
	options.insert(QStringLiteral("languageDetection"), true);
	options.insert(QStringLiteral("origin"), QStringLiteral("translation.web"));
	options.insert(QStringLiteral("sentenceSplitter"), true);

	QJsonObject requestBody;
	requestBody.insert(QStringLiteral("format"), QStringLiteral("text"));
	requestBody.insert(QStringLiteral("from"), from);
	requestBody.insert(QStringLiteral("to"), to);
	requestBody.insert(QStringLiteral("input"), textToTranslate);
	requestBody.insert(QStringLiteral("options"), options);

	const auto body = QJsonDocument(requestBody).toJson(QJsonDocument::Compact);

	QNetworkRequest req(QUrl(QString::fromLatin1(kReversoUrl)));
	const auto userAgent = randomDesktopUserAgent();
	req.setHeader(QNetworkRequest::UserAgentHeader, userAgent);
	req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
	req.setRawHeader(QByteArrayLiteral("Accept"), QByteArrayLiteral("application/json"));
	req.setRawHeader(QByteArrayLiteral("Origin"), QByteArrayLiteral("https://www.reverso.net"));
	req.setRawHeader(QByteArrayLiteral("Referer"), QByteArrayLiteral("https://www.reverso.net/"));

	QPointer<QNetworkReply> reply = _nam.post(req, body);

	auto timer = new QTimer(reply);
	timer->setSingleShot(true);
	timer->setInterval(15000);
	QObject::connect(timer,
					 &QTimer::timeout,
					 reply,
					 [reply]
					 {
						 if (!reply) return;
						 if (reply->isRunning()) reply->abort();
					 });
	timer->start();

	QObject::connect(reply,
					 &QNetworkReply::finished,
					 reply,
					 [reply, onSuccess = onSuccess, onFail = onFail, timer]
					 {
						 if (!reply) return;
						 timer->stop();
						 const auto guard = std::unique_ptr<QNetworkReply, void(*)(QNetworkReply *)>(
							 reply,
							 [](QNetworkReply *r) { r->deleteLater(); });
						 if (reply->error() != QNetworkReply::NoError) {
							 if (onFail) onFail(true);
							 return;
						 }
						 const auto body = reply->readAll();
						 QJsonParseError parseError{};
						 const auto doc = QJsonDocument::fromJson(body, &parseError);
						 if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
							 if (onFail) onFail(false);
							 return;
						 }
						 const auto translatedText = extractTranslation(doc.object());
						 if (translatedText.trimmed().isEmpty()) {
							 if (onFail) onFail(false);
							 return;
						 }
						 if (onSuccess) onSuccess(shouldWrapInHtml()
							 ? Html::htmlToEntities(translatedText)
							 : TextWithEntities{translatedText});
					 });

	return reply;
}

}

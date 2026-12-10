// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "llm.h"

#include "ayu/ayu_settings.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "main/main_session.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLocale>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace Ayu::Translator {
namespace {

constexpr auto kTimeoutMs = 90000;
constexpr auto kMaxContextChars = 6000;

QString SenderLabel(not_null<HistoryItem*> item) {
	if (item->out()) {
		return u"Me"_q;
	}
	const auto from = item->from();
	const auto name = from ? from->shortName() : QString();
	return name.isEmpty() ? u"Them"_q : name;
}

QString OneLine(QString text) {
	return text.replace(u'\n', u"\\n"_q);
}

// Up to 'limit' text messages loaded before the oldest message of the batch.
QStringList CollectContext(
		not_null<Main::Session*> session,
		const std::vector<FullMsgId> &ids,
		int limit) {
	auto oldest = FullMsgId();
	for (const auto &id : ids) {
		if (id.msg && (!oldest.msg || id.msg < oldest.msg)) {
			oldest = id;
		}
	}
	if (!oldest.msg || limit <= 0) {
		return {};
	}
	const auto first = session->data().message(oldest);
	if (!first) {
		return {};
	}
	auto before = std::vector<not_null<HistoryItem*>>();
	auto found = false;
	for (const auto &block : first->history()->blocks) {
		for (const auto &view : block->messages) {
			const auto item = view->data();
			if (item == first) {
				found = true;
				break;
			}
			if (!item->isService() && !item->originalText().text.trimmed().isEmpty()) {
				before.push_back(item);
			}
		}
		if (found) {
			break;
		}
	}
	if (!found) {
		return {};
	}
	auto result = QStringList();
	auto chars = 0;
	for (auto i = int(before.size()) - 1; i >= 0 && result.size() < limit; --i) {
		const auto line = u"[%1]: %2"_q.arg(SenderLabel(before[i]), OneLine(before[i]->originalText().text));
		chars += line.size();
		if (chars > kMaxContextChars) {
			break;
		}
		result.prepend(line);
	}
	return result;
}

QString LanguageName(const QString &code) {
	const auto locale = QLocale(code);
	const auto name = QLocale::languageToString(locale.language());
	return (locale.language() == QLocale::C || name.isEmpty())
		? code
		: u"%1 (%2)"_q.arg(name, code);
}

QString ExtractText(const QJsonObject &response) {
	auto result = QString();
	for (const auto &block : response.value(u"content"_q).toArray()) {
		const auto object = block.toObject();
		if (object.value(u"type"_q).toString() == u"text"_q) {
			result += object.value(u"text"_q).toString();
		}
	}
	return result;
}

} // namespace

LlmTranslator &LlmTranslator::instance() {
	static LlmTranslator inst;
	return inst;
}

LlmTranslator::LlmTranslator(QObject *parent)
	: BaseTranslator(parent) {
}

CallbackCancel LlmTranslator::startTranslation(
	const StartTranslationArgs &args
) {
	const auto &texts = args.parsedData.texts;
	const auto onSuccess = args.onSuccess;
	const auto onFail = args.onFail;
	const auto &settings = AyuSettings::getInstance();
	const auto url = QUrl(settings.llmTranslatorUrl.trimmed());
	if (texts.empty() || args.parsedData.toLang.trimmed().isEmpty() || !url.isValid() || url.isEmpty()) {
		if (onFail) onFail(false);
		return [] {};
	}

	const auto context = args.session
		? CollectContext(args.session, args.parsedData.ids, settings.llmTranslatorContext)
		: QStringList();
	auto numbered = QStringList();
	for (auto i = 0; i != int(texts.size()); ++i) {
		auto label = QString();
		if (args.session && i < int(args.parsedData.ids.size()) && args.parsedData.ids[i].msg) {
			if (const auto item = args.session->data().message(args.parsedData.ids[i])) {
				label = u"[%1]: "_q.arg(SenderLabel(item));
			}
		}
		numbered.push_back(u"%1. %2%3"_q.arg(i + 1).arg(label, OneLine(texts[i].text)));
	}

	const auto target = LanguageName(args.parsedData.toLang.trimmed());
	const auto system = u"You translate chat messages into %1 for the reader of the chat (\"Me\"). "
		"Translate the meaning, not word by word: use the earlier conversation to resolve who \"he\", \"she\" "
		"and \"I\" are when the source drops the subject, translate idioms and slang by meaning, keep names "
		"consistent, silently fix obvious typos, and keep the tone, emoji, @mentions, URLs and line breaks "
		"(written as \\n). A message already in %1 stays as it is. Do not add notes or explanations. "
		"Answer with only a JSON object {\"translations\": [...]} holding exactly one string per numbered "
		"message, in order."_q.arg(target);
	auto user = QString();
	if (!context.isEmpty()) {
		user += u"Earlier conversation, for context only (do not translate):\n"_q + context.join(u'\n') + u"\n\n"_q;
	}
	user += u"Translate these %1 messages:\n"_q.arg(texts.size()) + numbered.join(u'\n');

	auto message = QJsonObject();
	message.insert(u"role"_q, u"user"_q);
	message.insert(u"content"_q, user);
	auto body = QJsonObject();
	body.insert(u"model"_q, settings.llmTranslatorModel.trimmed().isEmpty() ? u"claude-haiku-5-5"_q : settings.llmTranslatorModel.trimmed());
	body.insert(u"max_tokens"_q, 8192);
	body.insert(u"temperature"_q, 0);
	body.insert(u"system"_q, system);
	body.insert(u"messages"_q, QJsonArray{ message });

	QNetworkRequest req(url);
	req.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_q);
	req.setRawHeader("anthropic-version", "2023-06-01");
	if (!settings.llmTranslatorKey.trimmed().isEmpty()) {
		req.setRawHeader("x-api-key", settings.llmTranslatorKey.trimmed().toUtf8());
	}
	req.setTransferTimeout(kTimeoutMs);

	const auto expected = int(texts.size());
	QPointer<QNetworkReply> reply = _nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
	QObject::connect(reply, &QNetworkReply::finished, reply, [reply, onSuccess, onFail, expected] {
		if (!reply) return;
		reply->deleteLater();
		const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		const auto raw = reply->readAll();
		if (reply->error() != QNetworkReply::NoError) {
			LOG(("LLM translator: HTTP %1, %2").arg(status).arg(QString::fromUtf8(raw.left(300))));
			if (onFail) onFail(status == 429 || status == 529 || status >= 500);
			return;
		}
		auto text = ExtractText(QJsonDocument::fromJson(raw).object()).trimmed();
		const auto from = text.indexOf(u'{');
		const auto till = text.lastIndexOf(u'}');
		const auto parsed = (from >= 0 && till > from)
			? QJsonDocument::fromJson(text.mid(from, till - from + 1).toUtf8()).object()
			: QJsonObject();
		const auto list = parsed.value(u"translations"_q).toArray();
		if (list.size() != expected) {
			LOG(("LLM translator: expected %1 translations, got %2").arg(expected).arg(list.size()));
			if (onFail) onFail(false);
			return;
		}
		auto result = std::vector<TextWithEntities>();
		result.reserve(expected);
		for (const auto &value : list) {
			auto translated = value.toString();
			translated.replace(u"\\n"_q, u"\n"_q);
			result.push_back(TextWithEntities{ translated });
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

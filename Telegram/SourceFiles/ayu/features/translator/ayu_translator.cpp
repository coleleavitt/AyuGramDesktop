// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2025
#include "ayu_translator.h"

#include <memory>
#include <optional>
#include <QtCore/QCryptographicHash>
#include <QtCore/QString>
#include <QtNetwork/QNetworkReply>

#include "api/api_text_entities.h"
#include "ayu/ayu_settings.h"
#include "ayu/features/translator/translation_cache.h"
#include "ayu/features/translator/translation_result_validation.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history_item.h"
#include "implementations/deepl.h"
#include "implementations/google.h"
#include "implementations/llm.h"
#include "implementations/reverso.h"
#include "implementations/telegram.h"
#include "implementations/yandex.h"
#include "main/main_session.h"

namespace Ayu::Translator {

// The selected provider first, then the rest by measured quality and
// reliability. "telegram" used to be silently replaced by Reverso here.
static std::vector<QString> getProviderChain(const QString &primary) {
	std::vector<QString> chain;
	const auto selected = primary.isEmpty() ? QStringLiteral("yandex") : primary;
	chain.push_back(selected);
	for (const auto &p : {
		QStringLiteral("yandex"),
		QStringLiteral("google"),
		QStringLiteral("deepl"),
		QStringLiteral("telegram"),
		QStringLiteral("reverso")
	}) {
		if (p != selected) {
			chain.push_back(p);
		}
	}
	return chain;
}

static CallbackCancel startWithProvider(const QString &provider, const StartTranslationArgs &args) {
	if (provider == "claude") {
		return LlmTranslator::instance().startTranslation(args);
	} else if (provider == "reverso") {
		return ReversoTranslator::instance().startTranslation(args);
	} else if (provider == "telegram") {
		return TelegramTranslator::instance().startTranslation(args);
	} else if (provider == "yandex") {
		return YandexTranslator::instance().startTranslation(args);
	} else if (provider == "deepl") {
		return DeepLTranslator::instance().startTranslation(args);
	} else if (provider == "google") {
		return GoogleTranslator::instance().startTranslation(args);
	}
	return ReversoTranslator::instance().startTranslation(args);
}

TranslateManager::Builder::Builder(
	TranslateManager &manager,
	Main::Session *session,
	const MTPflags<MTPmessages_translateText::Flags> &flags,
	const MTPInputPeer &peer,
	const MTPVector<MTPint> &id,
	const MTPVector<MTPTextWithEntities> &text,
	const MTPstring &to_lang
)
	: _manager(&manager)
	  , _session(session)
	  , _flags(flags)
	  , _peer(peer)
	  , _idList(id)
	  , _text(text)
	  , _toLang(to_lang) {
}

TranslateManager::Builder &TranslateManager::Builder::done(std::function<void(const Result &)> cb) {
	_done = std::move(cb);
	return *this;
}

TranslateManager::Builder &TranslateManager::Builder::fail(std::function<void(const MTP::Error &)> cb) {
	_fail = std::move(cb);
	return *this;
}

TranslateManager::Builder &TranslateManager::Builder::fail(std::function<void()> cb) {
	_fail = [cb = std::move(cb)](const MTP::Error &)
	{
		cb();
	};
	return *this;
}

mtpRequestId TranslateManager::Builder::send() {
	return _manager->performTranslation(*this);
}

void TranslateManager::Builder::cancel() {
	if (_id) {
		_manager->cancel(_id);
		_id = 0;
	}
}

TranslateManager::Builder TranslateManager::request(
	Main::Session *session,
	const MTPflags<MTPmessages_translateText::Flags> &flags,
	const MTPInputPeer &peer,
	const MTPVector<MTPint> &id,
	const MTPVector<MTPTextWithEntities> &text,
	const MTPstring &to_lang
) {
	return Builder(*this, session, flags, peer, id, text, to_lang);
}

mtpRequestId TranslateManager::performTranslation(Builder &req) {
	const auto id = _nextId++;
	_pending.emplace(
		id,
		Pending{
			.done = std::move(req._done),
			.fail = std::move(req._fail),
			.cancel = nullptr,
		}
	);
	req._id = id;

	std::vector<TextWithEntities> texts;
	std::vector<QString> cacheKeys;
	std::vector<TextWithEntities> resultTexts;
	std::vector<int> uncachedIndices;
	std::vector<TextWithEntities> uncachedTexts;

	const auto toLang = qs(req._toLang);
	const auto fromLang = QStringLiteral("auto");

	if (!req.texts().v.isEmpty()) {
		for (int i = 0; i < req.texts().v.size(); ++i) {
			const auto text = qs(req.texts().v[i].data().vtext());
			const auto entities = Api::EntitiesFromMTP(req.session(), req.texts().v[i].data().ventities().v);
			const auto textWithEntities = TextWithEntities{
				.text = text,
				.entities = entities
			};
			texts.push_back(textWithEntities);

			const auto key = generateCacheKey(text, entities, fromLang, toLang);
			cacheKeys.push_back(key);

			if (const auto cached = getFromCache(key)) {
				resultTexts.push_back(cached->translatedText);
			} else {
				resultTexts.push_back({});
				uncachedIndices.push_back(i);
				uncachedTexts.push_back(textWithEntities);
			}
		}
	} else if (!req.ids().v.isEmpty()) {
		if (const auto peerData = Data::PeerFromInputMTP(&req.session()->data(), req.peer())) {
			for (int i = 0; i < req.ids().v.size(); ++i) {
				const auto msgId = req.ids().v[i].v;
				if (const auto message = req.session()->data().message(peerData->id, msgId)) {
					const auto textWithEntities = message->originalText();
					texts.push_back(textWithEntities);

					const auto key = generateMessageCacheKey(peerData->id, msgId, fromLang, toLang);
					cacheKeys.push_back(key);

					if (const auto cached = getFromCache(key)) {
						resultTexts.push_back(cached->translatedText);
					} else {
						resultTexts.push_back({});
						uncachedIndices.push_back(i);
						uncachedTexts.push_back(textWithEntities);
					}
			} else {
				texts.push_back(TextWithEntities{ .text = QString() });
				cacheKeys.push_back(QString());
				resultTexts.push_back(TextWithEntities{ .text = QString() });
			}
			}
		}
	}

	if (texts.empty() || toLang.isEmpty()) {
		triggerFail(id);
		return id;
	}

	if (uncachedTexts.empty()) {
		auto vec = QVector<MTPTextWithEntities>();
		for (const auto &translatedText : resultTexts) {
			vec.push_back(MTP_textWithEntities(
				MTP_string(translatedText.text),
				Api::EntitiesToMTP(req.session(), translatedText.entities)));
		}
		const auto result = MTP_messages_translateResult(MTP_vector<MTPTextWithEntities>(vec));
		triggerDone(id, result);
		return id;
	}

	using Flag = MTPmessages_TranslateText::Flag;
	auto uncachedRequestData = PassedData{
		.flags = req.flags(),
		.peer = req.peer(),
		.idList = MTPVector<MTPint>(),
		.text = MTPVector<MTPTextWithEntities>(),
		.toLang = req.toLang(),
	};
	if (!req.texts().v.isEmpty()) {
		auto requestTexts = QVector<MTPTextWithEntities>();
		requestTexts.reserve(uncachedIndices.size());
		for (const auto index : uncachedIndices) {
			requestTexts.push_back(req.texts().v[index]);
		}
		uncachedRequestData.flags = MTP_flags(Flag::f_text);
		uncachedRequestData.peer = MTP_inputPeerEmpty();
		uncachedRequestData.text = MTP_vector<MTPTextWithEntities>(requestTexts);
	} else if (!req.ids().v.isEmpty()) {
		auto requestIds = QVector<MTPint>();
		requestIds.reserve(uncachedIndices.size());
		for (const auto index : uncachedIndices) {
			requestIds.push_back(req.ids().v[index]);
		}
		uncachedRequestData.flags = MTP_flags(Flag::f_peer | Flag::f_id);
		uncachedRequestData.peer = req.peer();
		uncachedRequestData.idList = MTP_vector<MTPint>(requestIds);
	}

	auto onFailPtr = std::make_shared<CallbackFail>();
	CallbackSuccess onSuccess = [this, id, resultTexts = std::move(resultTexts), cacheKeys = std::move(cacheKeys),
			uncachedIndices = std::move(uncachedIndices), texts = std::move(texts),
			fromLang, toLang, session = req.session(), onFailPtr](const std::vector<TextWithEntities> &translated) mutable
	{
		if (!IsCompleteTranslationResult(translated, static_cast<int>(uncachedIndices.size()))) {
			if (*onFailPtr) {
				(*onFailPtr)(false);
			} else {
				triggerFail(id);
			}
			return;
		}

		for (size_t i = 0; i < translated.size(); ++i) {
			const auto index = uncachedIndices[i];
			resultTexts[index] = translated[i];

			const auto &key = cacheKeys[index];
			if (!key.isEmpty()) {
				insertToCache(
					key,
					CacheEntry{
						.originalText = texts[index],
						.translatedText = translated[i],
						.fromLang = fromLang,
						.toLang = toLang
					}
				);
			}
		}

		auto vec = QVector<MTPTextWithEntities>();
		for (const auto &translatedText : resultTexts) {
			vec.push_back(MTP_textWithEntities(
				MTP_string(translatedText.text),
				Api::EntitiesToMTP(session, translatedText.entities)));
		}
		const auto result = MTP_messages_translateResult(MTP_vector<MTPTextWithEntities>(vec));
		triggerDone(id, result);
	};

	const auto &settings = AyuSettings::getInstance();
	const auto providerChain = std::make_shared<std::vector<QString>>(getProviderChain(settings.translationProvider));

	struct FallbackState
	{
		Main::Session *session;
		PassedData requestData;
		ParsedData parsedData;
		CallbackSuccess onSuccess;
	};

	auto shared = std::make_shared<FallbackState>(FallbackState{
		.session = req.session(),
		.requestData = std::move(uncachedRequestData),
		.parsedData = {
			.texts = uncachedTexts,
			.fromLang = fromLang,
			.toLang = toLang,
		},
		.onSuccess = std::move(onSuccess),
	});

	*onFailPtr = [this, id, providerChain, shared, onFailPtr](bool /*retryable*/)
	{
		const auto it = _pending.find(id);
		if (it == _pending.end()) return;

		it->second.providerIndex++;
		if (it->second.providerIndex >= static_cast<int>(providerChain->size())) {
			triggerFail(id);
			return;
		}

		auto args = StartTranslationArgs{
			.session = shared->session,
			.requestData = shared->requestData,
			.parsedData = shared->parsedData,
			.onSuccess = shared->onSuccess,
			.onFail = *onFailPtr,
		};

		it->second.cancel = startWithProvider((*providerChain)[it->second.providerIndex], args);
	};

	auto args = StartTranslationArgs{
		.session = shared->session,
		.requestData = shared->requestData,
		.parsedData = shared->parsedData,
		.onSuccess = shared->onSuccess,
		.onFail = *onFailPtr,
	};

	if (const auto it = _pending.find(id); it != _pending.end()) {
		it->second.cancel = startWithProvider((*providerChain)[0], args);
	}

	return id;
}

bool TranslateManager::cancel(mtpRequestId requestId) {
	const auto it = _pending.find(requestId);
	if (it == _pending.end()) return false;
	auto cancel = std::move(it->second.cancel);
	_pending.erase(it);
	if (cancel) {
		cancel();
	}
	return true;
}

bool TranslateManager::triggerDone(mtpRequestId id, const Result &result) {
	const auto it = _pending.find(id);
	if (it == _pending.end()) return false;
	auto cb = std::move(it->second.done);
	_pending.erase(it);
	if (cb) cb(result);
	return true;
}

bool TranslateManager::triggerFail(mtpRequestId id) {
	const auto it = _pending.find(id);
	if (it == _pending.end()) return false;
	auto cb = std::move(it->second.fail);
	_pending.erase(it);
	if (cb) cb(MTP::Error(MTP::Error::MTPLocal("RESPONSE_PARSE_FAILED", "Error parse failed.")));
	return true;
}

void TranslateManager::resetCache() {
	_cacheList.clear();
	_cacheMap.clear();

	// Fail what is in flight instead of dropping it: a dropped request never
	// called back, so the translate box spun forever.
	auto pending = std::move(_pending);
	_pending.clear();
	for (auto &[id, entry] : pending) {
		if (entry.cancel) {
			entry.cancel();
		}
		if (entry.fail) {
			entry.fail(MTP::Error(MTP::Error::MTPLocal("TRANSLATION_CANCELLED", "Translation provider changed.")));
		}
	}
}

CallbackCancel TranslateManager::translateBatch(
		not_null<Main::Session*> session,
		std::vector<BatchItem> items,
		const QString &toLang,
		BatchDoneOne doneOne,
		std::function<void()> doneAll) {
	struct State
	{
		Main::Session *session = nullptr;
		std::vector<BatchItem> items;
		std::vector<QString> hashes;
		std::vector<bool> delivered;
		QString toLang;
		std::vector<QString> chain;
		BatchDoneOne doneOne;
		std::function<void()> doneAll;
		CallbackCancel cancelCurrent;
		std::function<void(std::vector<int>, int)> run;
		int remaining = 0;
		bool finished = false;
	};
	const auto state = std::make_shared<State>();
	state->session = session;
	state->items = std::move(items);
	state->toLang = toLang;
	state->doneOne = std::move(doneOne);
	state->doneAll = std::move(doneAll);
	state->chain = getProviderChain(AyuSettings::getInstance().translationProvider);
	state->remaining = int(state->items.size());
	state->delivered.resize(state->items.size(), false);

	// The selected provider is part of the cache key, so switching providers
	// translates again, while fallback results for the same choice are reused.
	const auto primary = state->chain.front();
	for (const auto &item : state->items) {
		state->hashes.push_back(SourceHash(item.text) + u':' + primary);
	}

	const auto finish = [=] {
		if (state->finished) {
			return;
		}
		state->finished = true;
		state->cancelCurrent = nullptr;
		// run captures state, so clear it to break the cycle, but not while
		// it may still be on the stack.
		crl::on_main([state] {
			state->run = nullptr;
		});
		if (state->doneAll) {
			state->doneAll();
		}
	};
	const auto deliver = [=](int index, const TextWithEntities &text, const QString &provider, bool store) {
		if (state->finished || state->delivered[index]) {
			return;
		}
		state->delivered[index] = true;
		const auto &item = state->items[index];
		if (!text.empty()) {
			if (item.peer && item.msg) {
				RememberProvenance(FullMsgId(item.peer, item.msg), provider, state->toLang);
				if (store) {
					StoreCachedTranslation(
						state->session,
						item.peer,
						item.msg,
						state->toLang,
						state->hashes[index],
						text,
						provider);
				}
			}
			if (store) {
				insertToCache(
					generateCacheKey(item.text.text, item.text.entities, primary, state->toLang),
					CacheEntry{
						.originalText = item.text,
						.translatedText = text,
						.fromLang = QStringLiteral("auto"),
						.toLang = state->toLang,
						.provider = provider,
					});
			}
		}
		if (state->doneOne) {
			state->doneOne(index, text, provider);
		}
		if (--state->remaining <= 0) {
			finish();
		}
	};

	// 1. Cached results: the message's stored translation, then texts seen
	// earlier in this run (messages without an id, the translate box).
	auto pendingIndices = std::vector<int>();
	for (auto i = 0; i != int(state->items.size()); ++i) {
		const auto &item = state->items[i];
		if (item.text.text.trimmed().isEmpty() || toLang.isEmpty()) {
			deliver(i, {}, QString(), false);
			continue;
		}
		if (const auto cached = LoadCachedTranslation(session, item.peer, item.msg, toLang, state->hashes[i])) {
			deliver(i, cached->text, cached->provider, false);
			continue;
		}
		const auto key = generateCacheKey(item.text.text, item.text.entities, primary, toLang);
		if (const auto cached = getFromCache(key)) {
			deliver(i, cached->translatedText, cached->provider, true);
			continue;
		}
		pendingIndices.push_back(i);
	}
	if (state->finished) {
		return [] {};
	}

	// 2. Providers in order; each one only gets the items still missing.
	state->run = [=](std::vector<int> indices, int providerIndex) {
		if (state->finished) {
			return;
		}
		if (indices.empty() || providerIndex >= int(state->chain.size())) {
			for (const auto index : indices) {
				deliver(index, {}, QString(), false);
			}
			return;
		}
		const auto provider = state->chain[providerIndex];
		auto texts = std::vector<TextWithEntities>();
		auto ids = std::vector<FullMsgId>();
		auto mtpTexts = QVector<MTPTextWithEntities>();
		texts.reserve(indices.size());
		ids.reserve(indices.size());
		mtpTexts.reserve(indices.size());
		for (const auto index : indices) {
			const auto &item = state->items[index];
			const auto &text = item.text;
			texts.push_back(text);
			ids.push_back((item.peer && item.msg) ? FullMsgId(item.peer, item.msg) : FullMsgId());
			mtpTexts.push_back(MTP_textWithEntities(
				MTP_string(text.text),
				Api::EntitiesToMTP(state->session, text.entities, Api::ConvertOption::SkipLocal)));
		}
		using Flag = MTPmessages_TranslateText::Flag;
		const auto answered = std::make_shared<bool>(false);
		auto args = StartTranslationArgs{
			.session = state->session,
			.requestData = PassedData{
				.flags = MTP_flags(Flag::f_text),
				.peer = MTP_inputPeerEmpty(),
				.idList = MTPVector<MTPint>(),
				.text = MTP_vector<MTPTextWithEntities>(mtpTexts),
				.toLang = MTP_string(state->toLang),
			},
			.parsedData = ParsedData{
				.texts = std::move(texts),
				.fromLang = QStringLiteral("auto"),
				.toLang = state->toLang,
				.ids = std::move(ids),
			},
			.onSuccess = [=](const std::vector<TextWithEntities> &translated) {
				if (state->finished || *answered) {
					return;
				}
				*answered = true;
				auto failed = std::vector<int>();
				for (auto k = 0; k != int(indices.size()); ++k) {
					const auto ok = (k < int(translated.size()))
						&& !translated[k].text.trimmed().isEmpty()
						&& !LooksLikeServiceNotice(translated[k].text);
					if (ok) {
						deliver(indices[k], translated[k], provider, true);
					} else {
						failed.push_back(indices[k]);
					}
				}
				if (state->run) {
					state->run(std::move(failed), providerIndex + 1);
				}
			},
			.onFail = [=](bool) {
				if (state->finished || *answered) {
					return;
				}
				*answered = true;
				if (state->run) {
					state->run(indices, providerIndex + 1);
				}
			},
		};
		state->cancelCurrent = startWithProvider(provider, args);
	};
	state->run(std::move(pendingIndices), 0);

	return [=] {
		if (state->finished) {
			return;
		}
		state->finished = true;
		if (const auto cancel = base::take(state->cancelCurrent)) {
			cancel();
		}
		crl::on_main([state] {
			state->run = nullptr;
		});
	};
}

TranslateManager *TranslateManager::currentInstance() {
	return instance;
}

TranslateManager *TranslateManager::instance = nullptr;

void TranslateManager::init() {
	if (!instance) instance = new TranslateManager;
}

QString TranslateManager::generateCacheKey(const QString &text, const EntitiesInText &entities, const QString &fromLang, const QString &toLang) const {
	QByteArray data = text.toUtf8();
	for (const auto &entity : entities) {
		const auto offset = entity.offset();
		const auto length = entity.length();
		const auto type = entity.type();
		data.append(reinterpret_cast<const char *>(&offset), sizeof(offset));
		data.append(reinterpret_cast<const char *>(&length), sizeof(length));
		data.append(reinterpret_cast<const char *>(&type), sizeof(type));
	}
	const auto hash = QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex();
	return QStringLiteral("%1_%2_%3").arg(QString::fromLatin1(hash), fromLang, toLang);
}

QString TranslateManager::generateMessageCacheKey(PeerId peerId,
												  MsgId msgId,
												  const QString &fromLang,
												  const QString &toLang) const {
	return QStringLiteral("%1_%2_%3_%4").arg(peerId.value).arg(msgId.bare).arg(fromLang, toLang);
}

void TranslateManager::insertToCache(const QString &key, const CacheEntry &entry) {
	if (const auto it = _cacheMap.find(key); it != _cacheMap.end()) {
		_cacheList.erase(it->second);
		_cacheMap.erase(it);
	}

	_cacheList.emplace_front(key, entry);
	_cacheMap[key] = _cacheList.begin();

	if (_cacheList.size() > MAX_CACHE_SIZE) {
		removeLeastRecentlyUsed();
	}
}

std::optional<TranslateManager::CacheEntry> TranslateManager::getFromCache(const QString &key) {
	const auto it = _cacheMap.find(key);
	if (it == _cacheMap.end()) {
		return std::nullopt;
	}

	auto entry = it->second->second;
	_cacheList.erase(it->second);
	_cacheList.emplace_front(key, entry);
	_cacheMap[key] = _cacheList.begin();

	return entry;
}

void TranslateManager::removeLeastRecentlyUsed() {
	if (_cacheList.empty()) return;

	const auto &lru = _cacheList.back();
	_cacheMap.erase(lru.first);
	_cacheList.pop_back();
}

}

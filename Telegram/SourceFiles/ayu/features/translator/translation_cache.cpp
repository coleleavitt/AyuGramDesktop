// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/translator/translation_cache.h"

#include "ayu/data/ayu_database.h"
#include "base/unixtime.h"
#include "main/main_session.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>

#include <map>

namespace Ayu::Translator {
namespace {

constexpr auto kMaxProvenance = 20000;

std::map<FullMsgId, TranslationProvenance> &Provenance() {
	static auto result = std::map<FullMsgId, TranslationProvenance>();
	return result;
}

std::string SerializeEntities(const EntitiesInText &entities) {
	auto list = QJsonArray();
	for (const auto &entity : entities) {
		list.append(QJsonArray{
			int(entity.type()),
			entity.offset(),
			entity.length(),
			entity.data(),
		});
	}
	return QJsonDocument(list).toJson(QJsonDocument::Compact).toStdString();
}

EntitiesInText DeserializeEntities(const std::string &json, int textLength) {
	auto result = EntitiesInText();
	const auto document = QJsonDocument::fromJson(QByteArray::fromStdString(json));
	if (!document.isArray()) {
		return result;
	}
	for (const auto &value : document.array()) {
		const auto item = value.toArray();
		if (item.size() < 3) {
			continue;
		}
		const auto offset = item.at(1).toInt(-1);
		const auto length = item.at(2).toInt(-1);
		if (offset < 0 || length <= 0 || offset + length > textLength) {
			continue;
		}
		result.push_back(EntityInText(
			EntityType(item.at(0).toInt()),
			offset,
			length,
			item.size() > 3 ? item.at(3).toString() : QString()));
	}
	return result;
}

} // namespace

QString SourceHash(const TextWithEntities &text) {
	auto data = text.text.toUtf8();
	for (const auto &entity : text.entities) {
		data.append(QStringLiteral("|%1:%2:%3:").arg(int(entity.type())).arg(entity.offset()).arg(entity.length()).toUtf8());
		data.append(entity.data().toUtf8());
	}
	return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex());
}

std::optional<CachedTranslation> LoadCachedTranslation(
		not_null<Main::Session*> session,
		PeerId peer,
		MsgId msg,
		const QString &toLang,
		const QString &sourceHash) {
	if (!peer || !msg || toLang.isEmpty()) {
		return std::nullopt;
	}
	const auto row = AyuDatabase::getTranslation(
		session->userId().bare,
		peer.value,
		int(msg.bare),
		toLang.toStdString());
	if (!row || row->text.empty()) {
		return std::nullopt;
	}
	// sourceHash is "<text hash>:<selected provider>". Hand-seeded rows end in
	// ":manual" and are used whatever provider is selected, as long as the
	// message text is unchanged.
	const auto stored = QString::fromStdString(row->sourceHash);
	const auto textHash = sourceHash.section(u':', 0, 0);
	if (stored != sourceHash && stored != textHash + u":manual"_q) {
		return std::nullopt;
	}
	auto text = QString::fromStdString(row->text);
	auto entities = DeserializeEntities(row->entities, int(text.size()));
	return CachedTranslation{
		.text = TextWithEntities{ .text = std::move(text), .entities = std::move(entities) },
		.provider = QString::fromStdString(row->provider),
	};
}

void StoreCachedTranslation(
		not_null<Main::Session*> session,
		PeerId peer,
		MsgId msg,
		const QString &toLang,
		const QString &sourceHash,
		const TextWithEntities &translated,
		const QString &provider) {
	if (!peer || !msg || toLang.isEmpty() || translated.text.isEmpty()) {
		return;
	}
	AyuDatabase::putTranslation(TranslationCacheEntry{
		.fakeId = 0,
		.userId = static_cast<ID>(session->userId().bare),
		.dialogId = static_cast<ID>(peer.value),
		.messageId = int(msg.bare),
		.toLang = toLang.toStdString(),
		.sourceHash = sourceHash.toStdString(),
		.provider = provider.toStdString(),
		.text = translated.text.toStdString(),
		.entities = SerializeEntities(translated.entities),
		.entityCreateDate = int(base::unixtime::now()),
	});
}

void RememberProvenance(FullMsgId id, const QString &provider, const QString &toLang) {
	auto &map = Provenance();
	if (map.size() >= kMaxProvenance) {
		map.clear();
	}
	map[id] = TranslationProvenance{ .provider = provider, .toLang = toLang };
}

std::optional<TranslationProvenance> LookupProvenance(FullMsgId id) {
	const auto &map = Provenance();
	const auto i = map.find(id);
	return (i != map.end()) ? std::make_optional(i->second) : std::nullopt;
}

QString ProviderDisplayName(const QString &provider) {
	if (provider == u"yandex"_q) {
		return u"Yandex"_q;
	} else if (provider == u"google"_q) {
		return u"Google"_q;
	} else if (provider == u"deepl"_q) {
		return u"DeepL"_q;
	} else if (provider == u"reverso"_q) {
		return u"Reverso"_q;
	} else if (provider == u"telegram"_q) {
		return u"Telegram"_q;
	} else if (provider == u"claude"_q) {
		return u"Claude"_q;
	}
	return provider;
}

bool LooksLikeServiceNotice(const QString &text) {
	static const auto markers = {
		u"older version of DeepL"_q,
		u"update to the latest version"_q,
		u"Too many requests"_q,
		u"unusual traffic"_q,
	};
	for (const auto &marker : markers) {
		if (text.contains(marker, Qt::CaseInsensitive)) {
			return true;
		}
	}
	return false;
}

} // namespace Ayu::Translator

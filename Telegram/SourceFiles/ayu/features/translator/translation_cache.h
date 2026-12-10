// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <optional>
#include <QtCore/QString>

namespace Main {
class Session;
} // namespace Main

namespace Ayu::Translator {

struct CachedTranslation
{
	TextWithEntities text;
	QString provider;
};

struct TranslationProvenance
{
	QString provider;
	QString toLang;
};

// Hash of a message's original text and entities; a cached translation is only
// reused while the message still has this hash, so edits are translated again.
[[nodiscard]] QString SourceHash(const TextWithEntities &text);

[[nodiscard]] std::optional<CachedTranslation> LoadCachedTranslation(
	not_null<Main::Session*> session,
	PeerId peer,
	MsgId msg,
	const QString &toLang,
	const QString &sourceHash);

void StoreCachedTranslation(
	not_null<Main::Session*> session,
	PeerId peer,
	MsgId msg,
	const QString &toLang,
	const QString &sourceHash,
	const TextWithEntities &translated,
	const QString &provider);

// Which provider produced the translation currently attached to a message.
void RememberProvenance(FullMsgId id, const QString &provider, const QString &toLang);
[[nodiscard]] std::optional<TranslationProvenance> LookupProvenance(FullMsgId id);

[[nodiscard]] QString ProviderDisplayName(const QString &provider);

// Text that a provider returned instead of a translation (update notices,
// captchas, error pages). Such results are treated as failures.
[[nodiscard]] bool LooksLikeServiceNotice(const QString &text);

} // namespace Ayu::Translator

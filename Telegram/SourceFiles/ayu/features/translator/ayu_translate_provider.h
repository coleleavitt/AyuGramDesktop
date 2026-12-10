// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <translate_provider.h>

namespace Main {
class Session;
} // namespace Main

namespace Ayu::Translator {

// Chat translation (translate bar, auto-translate) through AyuGram's own
// providers and translation cache instead of Telegram's server.
[[nodiscard]] std::unique_ptr<Ui::TranslateProvider> CreateAyuTranslateProvider(
	not_null<Main::Session*> session);

} // namespace Ayu::Translator

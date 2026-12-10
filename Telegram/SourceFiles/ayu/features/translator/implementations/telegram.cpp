// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2025
#include "telegram.h"

#include <QtNetwork/QNetworkReply>

#include "api/api_text_entities.h"
#include "ayu/features/translator/translation_result_validation.h"
#include "main/main_session.h"

namespace Ayu::Translator {

TelegramTranslator &TelegramTranslator::instance() {
	static TelegramTranslator inst;
	return inst;
}

TelegramTranslator::TelegramTranslator(QObject *parent)
	: BaseTranslator(parent) {
}

CallbackCancel TelegramTranslator::startTranslation(
	const StartTranslationArgs &args
) {
	const auto requestId = args.session->api().request(MTPmessages_TranslateText(
		args.requestData.flags,
		args.requestData.peer,
		args.requestData.idList,
		args.requestData.text,
		args.requestData.toLang
	)).handleFloodErrors().done([=](const MTPmessages_TranslatedText &result)
	{
		const auto &data = result.data();
		const auto &list = data.vresult().v;
		const auto expected = static_cast<int>(args.parsedData.texts.size());
		if (list.size() != expected) {
			args.onFail(false);
		} else {
			auto vec = std::vector<TextWithEntities>();
			vec.reserve(list.size());
			for (const auto &item : list) {
				const auto &d = item.data();
				vec.push_back(TextWithEntities{
					.text = qs(d.vtext()),
					.entities = Api::EntitiesFromMTP(
						args.session,
						d.ventities().v)
					});
			}
			if (IsCompleteTranslationResult(vec, expected)) {
				args.onSuccess(vec);
			} else {
				args.onFail(false);
			}
		}
	}).fail([=](const MTP::Error &)
	{
		args.onFail(true);
	}).send();

	return [=]
	{
		args.session->api().request(requestId).cancel();
	};
}

}

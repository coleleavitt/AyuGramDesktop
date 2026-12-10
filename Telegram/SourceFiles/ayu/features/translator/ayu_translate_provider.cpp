// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/translator/ayu_translate_provider.h"

#include "ayu/features/translator/ayu_translator.h"
#include "base/weak_ptr.h"
#include "data/data_session.h"
#include "history/history_item.h"
#include "main/main_session.h"

#include <map>

namespace Ayu::Translator {
namespace {

class AyuTranslateProvider final
	: public Ui::TranslateProvider
	, public base::has_weak_ptr {
public:
	explicit AyuTranslateProvider(not_null<Main::Session*> session)
	: _session(session) {
		TranslateManager::init();
	}

	~AyuTranslateProvider() {
		for (const auto &[id, cancel] : base::take(_cancels)) {
			if (cancel) {
				cancel();
			}
		}
	}

	// Keep message ids in requests: they key the persistent cache and let the
	// context menu show which provider translated a message.
	[[nodiscard]] bool supportsMessageId() const override {
		return true;
	}

	void request(
			Ui::TranslateProviderRequest request,
			LanguageId to,
			Fn<void(Ui::TranslateProviderResult)> done) override {
		requestBatch(
			{ std::move(request) },
			to,
			[done = std::move(done)](int, Ui::TranslateProviderResult result) {
				done(std::move(result));
			},
			[] {});
	}

	void requestBatch(
			std::vector<Ui::TranslateProviderRequest> requests,
			const LanguageId &to,
			Fn<void(int, Ui::TranslateProviderResult)> doneOne,
			Fn<void()> doneAll) override {
		const auto manager = TranslateManager::currentInstance();
		if (requests.empty() || !manager) {
			for (auto i = 0; i != int(requests.size()); ++i) {
				doneOne(i, { .error = Ui::TranslateProviderError::Unknown });
			}
			doneAll();
			return;
		}
		auto items = std::vector<TranslateManager::BatchItem>();
		items.reserve(requests.size());
		for (auto &request : requests) {
			auto item = TranslateManager::BatchItem{
				.peer = PeerId(request.peerId),
				.msg = MsgId(request.msgId),
				.text = std::move(request.text),
			};
			if (item.text.empty() && item.peer && item.msg) {
				if (const auto message = _session->data().message(item.peer, item.msg)) {
					item.text = message->originalText();
				}
			}
			items.push_back(std::move(item));
		}
		const auto weak = base::make_weak(this);
		const auto id = ++_lastBatchId;
		auto cancel = manager->translateBatch(
			_session,
			std::move(items),
			to.twoLetterCode(),
			[=](int index, const TextWithEntities &text, const QString &) {
				if (!weak) {
					return;
				}
				doneOne(index, text.empty()
					? Ui::TranslateProviderResult{ .error = Ui::TranslateProviderError::Unknown }
					: Ui::TranslateProviderResult{ .text = text });
			},
			[=] {
				if (!weak) {
					return;
				}
				_finished.emplace(id);
				_cancels.erase(id);
				doneAll();
			});
		// A batch answered entirely from the cache has already finished here.
		if (weak && !_finished.erase(id)) {
			_cancels.emplace(id, std::move(cancel));
		}
	}

private:
	const not_null<Main::Session*> _session;
	std::map<uint64, CallbackCancel> _cancels;
	base::flat_set<uint64> _finished;
	uint64 _lastBatchId = 0;

};

} // namespace

std::unique_ptr<Ui::TranslateProvider> CreateAyuTranslateProvider(
		not_null<Main::Session*> session) {
	return std::make_unique<AyuTranslateProvider>(session);
}

} // namespace Ayu::Translator

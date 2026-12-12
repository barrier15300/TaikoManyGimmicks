#include "Core/Dialog.h"
#include "Util/Localization.h"

namespace tmg {

void Dialog::Show(const std::string& text, const std::string& caption, Icon icon) {
	const sys::MessageKind kind = icon == Icon::Error ? sys::MessageKind::Error
		: icon == Icon::Warning ? sys::MessageKind::Warning : sys::MessageKind::Information;
	sys::ShowMessage(text, caption, kind);
}

void Dialog::Notify(const std::string& text, const std::string& caption, bool quiet) {
	if (quiet) { sys::Log("notice [" + caption + "] " + text); }
	else { sys::PostNotice(text, caption, sys::MessageKind::Warning); }
}

bool Dialog::Confirm(const std::string& text, const std::string& caption, const Localization& lang) {
	return sys::Confirm(text, caption, lang.Tr("キャンセル"));
}

bool Dialog::AskRetry(const std::string& text, const std::string& caption, const Localization& lang) {
	return sys::AskRetry(text, caption, lang.Tr("再試行"), lang.Tr("戻る"));
}

} // namespace tmg

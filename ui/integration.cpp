// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/integration.h"

#include "ui/gl/gl_detection.h"
#include "ui/effects/appear_motion.h"
#include "ui/layers/box_layer_widget.h"
#include "ui/text/text_custom_emoji.h"
#include "ui/text/text_entity.h"
#include "ui/toast/toast.h"
#include "ui/widgets/menu/menu_common.h"
#include "ui/widgets/menu/menu_surface.h"
#include "ui/widgets/bubble_surface.h"
#include "ui/widgets/popup_backdrop.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"
#include "ui/basic_click_handlers.h"
#include "base/platform/base_platform_info.h"

namespace Ui {
namespace {

Integration *IntegrationInstance = nullptr;

} // namespace

void Integration::Set(not_null<Integration*> instance) {
	IntegrationInstance = instance;

#ifdef DESKTOP_APP_USE_ANGLE
	GL::ConfigureANGLE();
#endif
}

Integration &Integration::Instance() {
	Expects(IntegrationInstance != nullptr);

	return *IntegrationInstance;
}

bool Integration::Exists() {
	return (IntegrationInstance != nullptr);
}

void Integration::textActionsUpdated() {
}

void Integration::activationFromTopPanel() {
}

bool Integration::screenIsLocked() {
	return false;
}

std::shared_ptr<ClickHandler> Integration::createLinkHandler(
		const EntityLinkData &data,
		const Text::MarkedContext &context) {
	switch (data.type) {
	case EntityType::CustomUrl:
		return !data.data.isEmpty()
			? std::make_shared<UrlClickHandler>(data.data, false)
			: nullptr;
	case EntityType::Email:
	case EntityType::Url:
		return !data.data.isEmpty()
			? std::make_shared<UrlClickHandler>(
				data.data,
				data.shown == EntityLinkShown::Full)
			: nullptr;
	}
	return nullptr;
}

// bool Integration::allowClickHandlerActivation(
// 		const std::shared_ptr<ClickHandler> &handler,
// 		const ClickContext &context) {
// 	return true;
// }

bool Integration::handleUrlClick(
		const QString &url,
		const QVariant &context) {
	return false;
}

bool Integration::copyPreOnClick(const QVariant &context) {
	Toast::Show(u"Code copied to clipboard."_q);
	return true;
}

QString Integration::convertTagToMimeTag(const QString &tagId) {
	return tagId;
}

const Emoji::One *Integration::defaultEmojiVariant(const Emoji::One *emoji) {
	return emoji;
}

rpl::producer<> Integration::forcePopupMenuHideRequests() {
	return rpl::never<rpl::empty_value>();
}

std::unique_ptr<LayerWidget> Integration::createBoxLayer(
		QWidget *parent,
		not_null<LayerStackDelegate*> delegate,
		object_ptr<BoxContent> box) {
	return std::make_unique<BoxLayerWidget>(parent, delegate, std::move(box));
}

BoxSurround Integration::boxSurround() {
	return { .radius = st::boxRadius };
}

AppearMotion Integration::toastAppearMotion() {
	return {};
}

AppearMotion Integration::menuAppearMotion() {
	return {};
}

std::unique_ptr<Menu::Surface> Integration::createMenuSurface(
		not_null<Menu::Menu*> menu) {
	return nullptr;
}

Menu::RowSizes Integration::menuRowSizes(
		const style::Menu &st,
		const style::MenuSeparator &separator) {
	return {
		.padding = st.itemPadding,
		.separator = separator.padding,
		.separatorWidth = separator.width,
		.rightSkip = st.itemRightSkip,
		.iconPosition = st.itemIconPosition,
		.widthMin = st.widthMin,
		.widthMax = st.widthMax,
	};
}

Menu::FrameSizes Integration::menuFrameSizes(const style::PopupMenu &st) {
	return { .padding = st.scrollPadding, .radius = st.radius };
}

std::unique_ptr<BubbleSurface> Integration::createBubbleSurface(
		not_null<RpWidget*> bubble) {
	return nullptr;
}

BubbleSizes Integration::bubbleSizes(
		BubbleKind kind,
		const BubbleSizes &native) {
	return native;
}

std::unique_ptr<PopupBackdrop> Integration::createPopupBackdrop(
		not_null<RpWidget*> popup) {
	return nullptr;
}

QString Integration::phraseContextCopyText() {
	return "Copy text";
}

QString Integration::phraseContextCopyEmail() {
	return "Copy email";
}

QString Integration::phraseContextCopyLink() {
	return "Copy link";
}

QString Integration::phraseContextCopySelected() {
	return "Copy to clipboard";
}

QString Integration::phraseFormattingTitle() {
	return "Formatting";
}

QString Integration::phraseFormattingLinkCreate() {
	return "Create link";
}

QString Integration::phraseFormattingLinkEdit() {
	return "Edit link";
}

QString Integration::phraseFormattingClear() {
	return "Plain text";
}

QString Integration::phraseFormattingBold() {
	return "Bold";
}

QString Integration::phraseFormattingItalic() {
	return "Italic";
}

QString Integration::phraseFormattingUnderline() {
	return "Underline";
}

QString Integration::phraseFormattingStrikeOut() {
	return "Strike-through";
}

QString Integration::phraseFormattingBlockquote() {
	return "Quote";
}

QString Integration::phraseFormattingMonospace() {
	return "Monospace";
}

QString Integration::phraseFormattingSpoiler() {
	return "Spoiler";
}

QString Integration::phraseFormattingDate() {
	return "Date";
}

QString Integration::phraseButtonOk() {
	return "OK";
}

QString Integration::phraseButtonClose() {
	return "Close";
}

QString Integration::phraseButtonCancel() {
	return "Cancel";
}

QString Integration::phrasePanelCloseWarning() {
	return "Warning";
}

QString Integration::phrasePanelCloseUnsaved() {
	return "Changes that you made may not be saved.";
}

QString Integration::phrasePanelCloseAnyway() {
	return "Close anyway";
}

QString Integration::phraseBotSharePhone() {
	return "Do you want to share your phone number with this bot?";
}

QString Integration::phraseBotSharePhoneTitle() {
	return "Phone number";
}

QString Integration::phraseBotSharePhoneConfirm() {
	return "Share";
}

QString Integration::phraseBotAllowWrite() {
	return "Do you want to allow this bot to write you?";
}

QString Integration::phraseBotAllowWriteTitle() {
	return "Allow write";
}

QString Integration::phraseBotAllowWriteConfirm() {
	return "Allow";
}

QString Integration::phraseQuoteHeaderCopy() {
	return "copy";
}

QString Integration::phraseMinimize() {
	return "Minimize";
}

QString Integration::phraseMaximize() {
	return "Maximize";
}

QString Integration::phraseRestore() {
	return "Restore";
}

} // namespace Ui

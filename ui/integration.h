// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "base/basic_types.h"
#include "base/object_ptr.h"

#include <rpl/producer.h>

#include <any>
#include <memory>

// Methods that must be implemented outside lib_ui.

class QString;
class QWidget;
class QVariant;

struct TextParseOptions;
class ClickHandler;
struct ClickContext;
struct EntityLinkData;

namespace style {
struct Menu;
struct MenuSeparator;
struct PopupMenu;
} // namespace style

namespace Ui {

class BoxContent;
struct AppearMotion;
struct BoxSurround;
class LayerStackDelegate;
class LayerWidget;

class RpWidget;
class BubbleSurface;
class PopupBackdrop;
enum class BubbleKind;
struct BubbleSizes;

namespace Menu {
class Menu;
class Surface;
struct RowSizes;
struct FrameSizes;
} // namespace Menu

namespace Emoji {
class One;
} // namespace Emoji

namespace Text {
class CustomEmoji;
struct MarkedContext;
} // namespace Text

class Integration {
public:
	static void Set(not_null<Integration*> instance);
	static Integration &Instance();
	static bool Exists();

	virtual void postponeCall(FnMut<void()> &&callable) = 0;
	virtual void registerLeaveSubscription(not_null<QWidget*> widget) = 0;
	virtual void unregisterLeaveSubscription(not_null<QWidget*> widget) = 0;

	[[nodiscard]] virtual QString emojiCacheFolder() = 0;
	[[nodiscard]] virtual QString fontsCacheFolder() = 0;
	[[nodiscard]] virtual QString openglCheckFilePath() = 0;
	[[nodiscard]] virtual QString angleBackendFilePath() = 0;

	virtual void textActionsUpdated();
	virtual void activationFromTopPanel();
	virtual void touchCounterIncrement() = 0;
	[[nodiscard]] virtual int touchCounterNow() = 0;

	[[nodiscard]] virtual bool screenIsLocked();

	[[nodiscard]] virtual std::shared_ptr<ClickHandler> createLinkHandler(
		const EntityLinkData &data,
		const Text::MarkedContext &context);
	[[nodiscard]] virtual bool handleUrlClick(
		const QString &url,
		const QVariant &context);
	[[nodiscard]] virtual bool copyPreOnClick(const QVariant &context);
	[[nodiscard]] virtual QString convertTagToMimeTag(const QString &tagId);
	[[nodiscard]] virtual const Emoji::One *defaultEmojiVariant(
		const Emoji::One *emoji);
	// [[nodiscard]] virtual bool allowClickHandlerActivation(
	// 	const std::shared_ptr<ClickHandler> &handler,
	// 	const ClickContext &context);

	[[nodiscard]] virtual rpl::producer<> forcePopupMenuHideRequests();

	// The frame a box is shown in, a BoxLayerWidget unless overridden.
	[[nodiscard]] virtual std::unique_ptr<LayerWidget> createBoxLayer(
		QWidget *parent,
		not_null<LayerStackDelegate*> delegate,
		object_ptr<BoxContent> box);
	[[nodiscard]] virtual BoxSurround boxSurround();
	[[nodiscard]] virtual AppearMotion toastAppearMotion();
	[[nodiscard]] virtual AppearMotion menuAppearMotion();

	// Draws a menu under its rows. The rows paint themselves without one.
	[[nodiscard]] virtual std::unique_ptr<Menu::Surface> createMenuSurface(
		not_null<Menu::Menu*> menu);
	[[nodiscard]] virtual Menu::RowSizes menuRowSizes(
		const style::Menu &st,
		const style::MenuSeparator &separator);
	[[nodiscard]] virtual Menu::FrameSizes menuFrameSizes(
		const style::PopupMenu &st);

	// Draws a tooltip or a toast under its content.
	[[nodiscard]] virtual auto createBubbleSurface(not_null<RpWidget*> bubble)
		-> std::unique_ptr<BubbleSurface>;
	[[nodiscard]] virtual BubbleSizes bubbleSizes(
		BubbleKind kind,
		const BubbleSizes &native);

	// What is seen behind a popup, asked for each time it is shown, when its
	// native window exists. It paints its background itself without one.
	[[nodiscard]] virtual auto createPopupBackdrop(not_null<RpWidget*> popup)
		-> std::unique_ptr<PopupBackdrop>;

	[[nodiscard]] virtual QString phraseContextCopyText();
	[[nodiscard]] virtual QString phraseContextCopyEmail();
	[[nodiscard]] virtual QString phraseContextCopyLink();
	[[nodiscard]] virtual QString phraseContextCopySelected();
	[[nodiscard]] virtual QString phraseFormattingTitle();
	[[nodiscard]] virtual QString phraseFormattingLinkCreate();
	[[nodiscard]] virtual QString phraseFormattingLinkEdit();
	[[nodiscard]] virtual QString phraseFormattingClear();
	[[nodiscard]] virtual QString phraseFormattingBold();
	[[nodiscard]] virtual QString phraseFormattingItalic();
	[[nodiscard]] virtual QString phraseFormattingUnderline();
	[[nodiscard]] virtual QString phraseFormattingStrikeOut();
	[[nodiscard]] virtual QString phraseFormattingBlockquote();
	[[nodiscard]] virtual QString phraseFormattingMonospace();
	[[nodiscard]] virtual QString phraseFormattingSpoiler();
	[[nodiscard]] virtual QString phraseFormattingDate();
	[[nodiscard]] virtual QString phraseButtonOk();
	[[nodiscard]] virtual QString phraseButtonClose();
	[[nodiscard]] virtual QString phraseButtonCancel();
	[[nodiscard]] virtual QString phrasePanelCloseWarning();
	[[nodiscard]] virtual QString phrasePanelCloseUnsaved();
	[[nodiscard]] virtual QString phrasePanelCloseAnyway();
	[[nodiscard]] virtual QString phraseBotSharePhone();
	[[nodiscard]] virtual QString phraseBotSharePhoneTitle();
	[[nodiscard]] virtual QString phraseBotSharePhoneConfirm();
	[[nodiscard]] virtual QString phraseBotAllowWrite();
	[[nodiscard]] virtual QString phraseBotAllowWriteTitle();
	[[nodiscard]] virtual QString phraseBotAllowWriteConfirm();
	[[nodiscard]] virtual QString phraseQuoteHeaderCopy();
	[[nodiscard]] virtual QString phraseMinimize();
	[[nodiscard]] virtual QString phraseMaximize();
	[[nodiscard]] virtual QString phraseRestore();

};

} // namespace Ui

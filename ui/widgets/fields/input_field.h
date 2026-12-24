// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "base/flat_set.h"
#include "base/timer.h"
#include "ui/emoji_config.h"
#include "ui/rp_widget.h"
#include "ui/effects/animations.h"
#include "ui/text/text_entity.h"

#include <rpl/variable.h>

#include <QtGui/QTextCursor>
#include <QShortcut>

#include <any>

class QMenu;
class QShortcut;
class QTextEdit;
class QTextBlock;
class QContextMenuEvent;
class QPainter;

namespace Ui::Text {
struct MarkedContext;
struct QuotePaintCache;
} // namespace Ui::Text

namespace style {
struct InputField;
} // namespace style

namespace Ui {

const auto kClearFormatSequence = QKeySequence("ctrl+shift+n");
const auto kStrikeOutSequence = QKeySequence("ctrl+shift+x");
const auto kBlockquoteSequence = QKeySequence("ctrl+shift+.");
const auto kMonospaceSequence = QKeySequence("ctrl+shift+m");
const auto kEditLinkSequence = QKeySequence("ctrl+k");
const auto kSpoilerSequence = QKeySequence("ctrl+shift+p");
const auto kEditDateSequence = QKeySequence("ctrl+shift+d");

class PopupMenu;
class RippleAnimation;
class InputField;

void InsertEmojiAtCursor(QTextCursor cursor, EmojiPtr emoji);
void InsertCustomEmojiAtCursor(
	not_null<InputField*> field,
	QTextCursor cursor,
	const QString &text,
	const QString &link);

struct InstantReplaces {
	struct Node {
		QString text;
		std::map<QChar, Node> tail;
	};

	void add(const QString &what, const QString &with);

	static const InstantReplaces &Default();
	static const InstantReplaces &TextOnly();

	int maxLength = 0;
	Node reverseMap;

};

enum class InputSubmitSettings {
	Enter,
	CtrlEnter,
	Both,
	None,
};

enum class MarkdownSet {
	All,
	Notes,
};

class CustomFieldObject;

struct MarkdownEnabled {
	base::flat_set<QString> tagsSubset;
	bool typedTags = true;
	bool instantTags = false;

	friend inline bool operator==(
		const MarkdownEnabled &,
		const MarkdownEnabled &) = default;
};
struct MarkdownDisabled {
	friend inline bool operator==(
		const MarkdownDisabled &,
		const MarkdownDisabled &) = default;
};
struct MarkdownEnabledState {
	std::variant<MarkdownDisabled, MarkdownEnabled> data;

	[[nodiscard]] bool disabled() const;
	[[nodiscard]] bool enabledForTag(QStringView tag) const;
	[[nodiscard]] bool typedTagsEnabled() const;
	[[nodiscard]] bool instantTagsEnabled() const;

	friend inline bool operator==(
		const MarkdownEnabledState &,
		const MarkdownEnabledState &) = default;
};
struct InputFieldTextRange {
	int from = 0;
	int till = 0;

	friend inline bool operator==(
		InputFieldTextRange,
		InputFieldTextRange) = default;

	[[nodiscard]] bool empty() const {
		return (till <= from);
	}
};
struct InputFieldSpoilerRect {
	QRect geometry;
	bool blockquote = false;
};

class InputField : public RpWidget {
public:
	enum class Mode {
		SingleLine,
		NoNewlines,
		MultiLine,
	};
	using TagList = TextWithTags::Tags;

	struct MarkdownTag {
		// With each emoji being QChar::ObjectReplacementCharacter.
		int internalStart = 0;
		int internalLength = 0;

		// Adjusted by emoji to match _lastTextWithTags.
		int adjustedStart = 0;
		int adjustedLength = 0;

		bool closed = false;
		QString tag;
	};

	struct TabbedRequest {
		bool backward = false;
		bool handled = false;

		// Set when Tab should follow the default focus order instead: in
		// screen reader mode the buttons and settings around the fields
		// are Tab stops, and a handler that would only pass the focus on
		// to another field is expected to leave the request alone. One
		// that uses Tab for something else - accepting a suggestion -
		// goes ahead as usual.
		bool defaultOrder = false;
	};
	static const QString kTagBold;
	static const QString kTagItalic;
	static const QString kTagUnderline;
	static const QString kTagStrikeOut;
	static const QString kTagCode;
	static const QString kTagPre;
	static const QString kTagSpoiler;
	static const QString kTagBlockquote;
	static const QString kTagBlockquoteCollapsed;
	static const QString kTagIvMarked;
	static const QString kTagIvSubscript;
	static const QString kTagIvSuperscript;
	static const QString kTagIvMath;
	static const QString kCustomEmojiTagStart;
	static const QString kCustomDateTagStart;
	static const int kCollapsedQuoteFormat; // QTextFormat::ObjectTypes
	static const int kCustomEmojiFormat; // QTextFormat::ObjectTypes
	static const int kCustomEmojiId; // QTextFormat::Property
	static const int kCustomEmojiLink; // QTextFormat::Property
	static const int kQuoteId; // QTextFormat::Property
	static const int kMisspelledProperty; // QTextFormat::Property

	InputField(
		QWidget *parent,
		const style::InputField &st,
		rpl::producer<QString> placeholder,
		const QString &value = QString());
	InputField(
		QWidget *parent,
		const style::InputField &st,
		Mode mode,
		rpl::producer<QString> placeholder,
		const QString &value);
	InputField(
		QWidget *parent,
		const style::InputField &st,
		Mode mode = Mode::SingleLine,
		rpl::producer<QString> placeholder = nullptr,
		const TextWithTags &value = TextWithTags());

	QAccessible::Role accessibilityRole() override {
		return QAccessible::Role::EditableText;
	}
	QString accessibilityName() override {
		return _placeholderFull.current();
	}

	[[nodiscard]] const style::InputField &st() const {
		return _st;
	}

	void showError();
	void showErrorNoFocus();
	void hideError();

	void setMaxLength(int maxLength);
	void setMinHeight(int minHeight);
	void setMaxHeight(int maxHeight);
	void setMode(Mode mode);

	[[nodiscard]] const TextWithTags &getTextWithTags() const {
		return _lastTextWithTags;
	}
	[[nodiscard]] const std::vector<MarkdownTag> &getMarkdownTags() const {
		return _lastMarkdownTags;
	}
	[[nodiscard]] TextWithTags getTextWithTagsPart(
		int start,
		int end = -1) const;
	[[nodiscard]] TextWithTags getTextWithAppliedMarkdown() const;
	void insertTag(const QString &text, QString tagId = QString());
	[[nodiscard]] bool empty() const {
		return _lastTextWithTags.text.isEmpty();
	}
	enum class HistoryAction {
		NewEntry,
		MergeEntry,
		Clear,
	};
	void setTextWithTags(
		const TextWithTags &textWithTags,
		HistoryAction historyAction = HistoryAction::NewEntry);

	// If you need to make some preparations of tags before putting them to QMimeData
	// (and then to clipboard or to drag-n-drop object), here is a strategy for that.
	void setTagMimeProcessor(Fn<QString(QStringView)> processor);
	void setCustomTextContext(
		Text::MarkedContext context,
		Fn<bool()> pausedEmoji = nullptr,
		Fn<bool()> pausedSpoiler = nullptr);

	struct EditLinkSelection {
		int from = 0;
		int till = 0;
	};
	enum class EditLinkAction {
		Check,
		Edit,
	};
	enum class EditLinkItems : uchar {
		None,
		DateOnly,
		LinkAndDate,
	};
	void setEditLinkCallback(
		Fn<bool(
			EditLinkSelection selection,
			TextWithTags text,
			QString link,
			EditLinkAction action)> callback,
		EditLinkItems items = EditLinkItems::LinkAndDate);
	void setEditLanguageCallback(
		Fn<void(QString now, Fn<void(QString)> save)> callback);
	enum class OpenLinkAction {
		Check,
		Open,
	};
	void setOpenLinkCallback(
		Fn<bool(EntityLinkData link, OpenLinkAction action)> callback);

	// A hook gets a chance to customize the popup menu the field is about to
	// show. It runs synchronously during the menu build; for hooks that need
	// async data before the menu can be shown (spell checking), call
	// awaitAsyncWork() and invoke the returned callback once finished - the
	// menu is shown only after every such callback has fired.
	struct ContextMenuRequest {
		not_null<QMenu*> menu;
		not_null<QContextMenuEvent*> event;
		Fn<void(Fn<void(not_null<PopupMenu*>)>)> customizePopupMenu;
		Fn<Fn<void()>()> awaitAsyncWork;
	};
	using ContextMenuHook = Fn<void(ContextMenuRequest)>;

	void setPlaceholderColorOverride(const style::color &color);
	void updatePalette();

	void setDocumentMargin(float64 margin);
	void setAdditionalMargin(int margin);
	void setAdditionalMargins(QMargins margins);

	void setInstantReplaces(const InstantReplaces &replaces);
	void setInstantReplacesEnabled(
		rpl::producer<bool> enabled,
		rpl::producer<bool> systemTextReplacesEnabled = {});
	void setMarkdownReplacesEnabled(bool enabled);
	void setMarkdownReplacesEnabled(rpl::producer<MarkdownEnabledState> enabled);
	void setInstantViewEditorTagsEnabled(bool enabled);
	[[nodiscard]] bool instantViewEditorTagsEnabled() const {
		return _instantViewEditorTagsEnabled;
	}
	void addContextMenuHook(ContextMenuHook hook);
	void commitInstantReplacement(
		int from,
		int till,
		const QString &with,
		const QString &customEmojiData);
	void commitMarkdownLinkEdit(
		EditLinkSelection selection,
		const TextWithTags &textWithTags,
		const QString &link);
	[[nodiscard]] InputFieldTextRange selectionEditMarkdownTagRange(
		InputFieldTextRange selection,
		const QString &tag) const;
	void commitMarkdownTagEdit(
		InputFieldTextRange range,
		const QString &tag,
		const QString &text);
	[[nodiscard]] bool isMarkdownTagActive(const QString &tag) const;
	[[nodiscard]] QString selectionMarkdownTagForToggle(
		const QString &tag) const;
	void toggleCurrentMarkdownTag(const QString &tag);
	void clearCurrentMarkdown();
	[[nodiscard]] bool hasCurrentMarkdownLink() const;
	void editCurrentMarkdownLink();
	[[nodiscard]] static bool IsValidMarkdownLink(QStringView link);
	[[nodiscard]] static bool IsCustomEmojiLink(QStringView link);
	[[nodiscard]] static QString CustomEmojiLink(QStringView entityData);
	[[nodiscard]] static QString CustomEmojiEntityData(QStringView link);
	[[nodiscard]] static bool IsCustomDateLink(QStringView link);
	[[nodiscard]] static bool IsInstantViewEditorTag(QStringView tag);
	[[nodiscard]] static bool IsInstantViewAnchorLink(QStringView link);

	[[nodiscard]] const QString &getLastText() const {
		return _lastTextWithTags.text;
	}
	void setPlaceholder(
		rpl::producer<QString> placeholder,
		int afterSymbols = 0);
	void setPlaceholderHidden(bool forcePlaceholderHidden);
	void setDisplayFocused(bool focused);
	[[nodiscard]] QMargins fullTextMargins() const;
	void finishAnimating();
	void setFocusFast() {
		setDisplayFocused(true);
		setFocus();
	}

	QSize sizeHint() const override;
	QSize minimumSizeHint() const override;

	bool hasText() const;
	void selectAll();

	bool isUndoAvailable() const;
	bool isRedoAvailable() const;
	void undo();
	void redo();

	[[nodiscard]] MarkdownEnabledState markdownEnabledState() const {
		return _markdownEnabledState;
	}

	void setMarkdownSet(MarkdownSet set);

	using SubmitSettings = InputSubmitSettings;
	void setSubmitSettings(SubmitSettings settings);
	static bool ShouldSubmit(
		SubmitSettings settings,
		Qt::KeyboardModifiers modifiers);
	void customUpDown(bool isCustom);
	int borderAnimationStart() const;

	not_null<QTextDocument*> document();
	not_null<const QTextDocument*> document() const;
	void setTextCursor(const QTextCursor &cursor);
	void setCursorPosition(int position);
	QTextCursor textCursor() const;
	void setText(const QString &text);
	void clear();
	bool hasFocus() const;
	void setFocus();
	void clearFocus();
	void ensureCursorVisible();
	Qt::InputMethodHints inputMethodHints() const;
	void setInputMethodHints(Qt::InputMethodHints hints);
	not_null<QTextEdit*> rawTextEdit();
	not_null<const QTextEdit*> rawTextEdit() const;

	enum class MimeAction {
		Check,
		Insert,
	};
	using MimeDataHook = Fn<bool(
		not_null<const QMimeData*> data,
		MimeAction action)>;
	void setMimeDataHook(MimeDataHook hook) {
		_mimeDataHook = std::move(hook);
	}

	const rpl::variable<int> &scrollTop() const;
	int scrollTopMax() const;
	void scrollTo(int top);

	struct DocumentChangeInfo {
		int position = 0;
		int added = 0;
		int removed = 0;
	};
	auto documentContentsChanges() {
		return _documentContentsChanges.events();
	}
	auto markdownTagApplies() {
		return _markdownTagApplies.events();
	}

	void setPreCache(Fn<not_null<Ui::Text::QuotePaintCache*>()> make);
	void setBlockquoteCache(Fn<not_null<Ui::Text::QuotePaintCache*>()> make);

	[[nodiscard]] bool menuShown() const;
	[[nodiscard]] rpl::producer<bool> menuShownValue() const;

	[[nodiscard]] rpl::producer<> heightChanges() const;
	[[nodiscard]] rpl::producer<bool> focusedChanges() const;
	[[nodiscard]] rpl::producer<not_null<TabbedRequest*>> tabbed() const;
	[[nodiscard]] rpl::producer<> cancelled() const;
	[[nodiscard]] rpl::producer<> changes() const;
	[[nodiscard]] rpl::producer<Qt::KeyboardModifiers> submits() const;
	void forceProcessContentsChanges();

	~InputField();

protected:
	void startPlaceholderAnimation();
	void startBorderAnimation();

	void paintEvent(QPaintEvent *e) override;
	void focusInEvent(QFocusEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void contextMenuEvent(QContextMenuEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	class Inner;
	friend class Inner;
	friend class CustomFieldObject;
	friend class FieldSpoilerOverlay;
	using TextRange = InputFieldTextRange;
	using SpoilerRect = InputFieldSpoilerRect;
	enum class MarkdownActionType {
		ToggleTag,
		EditLink,
		EditDate,
	};
	struct MarkdownAction {
		QKeySequence sequence;
		QString tag;
		MarkdownActionType type = MarkdownActionType::ToggleTag;
	};
	struct InputMethodCommit {
		[[nodiscard]] static bool Paste(
			not_null<InputField*> field,
			not_null<QInputMethodEvent*> e);
		[[nodiscard]] static bool Perform(
			not_null<QTextEdit*> edit,
			not_null<QInputMethodEvent*> e,
			Fn<void(not_null<QInputMethodEvent*>)> forward);
	};
	struct ContentsChange {
		[[nodiscard]] static bool Compose(
			QStringView before,
			QStringView after,
			int &position,
			int &removed,
			int &added);
	};

	void handleContentsChanged();
	void refreshSpoilerOverlay();
	void updateRootFrameFormat();
	bool viewportEventInner(QEvent *e);

	void applyPaletteColors(bool onlyIfChanged);
	void refreshPlaceholder(const QString &text);
	int placeholderSkipWidth() const;
	[[nodiscard]] QMargins placeholderPaintMargins() const;
	[[nodiscard]] float64 nonScaledPlaceholderBaseline() const;

	[[nodiscard]] static std::vector<MarkdownAction> MarkdownActions();
	[[nodiscard]] static std::vector<MarkdownAction> MarkdownActionsNotes();
	void setupMarkdownShortcuts();
	bool executeMarkdownAction(MarkdownAction action);

	bool heightAutoupdated();
	void checkContentHeight();
	void setErrorShown(bool error);

	void focusInEventInner(QFocusEvent *e);
	void focusOutEventInner(QFocusEvent *e);
	void setFocused(bool focused);
	void keyPressEventInner(QKeyEvent *e);
	void keyReleaseEventInner(QKeyEvent *e);
	void contextMenuEventInner(QContextMenuEvent *e);
	void dropEventInner(QDropEvent *e);
	void inputMethodEventInner(QInputMethodEvent *e);
	void updateInnerInputMethodHints();
	void paintEventInner(QPaintEvent *e);
	void paintQuotes(QPaintEvent *e);
#ifndef QT_SPELLCHECK_UNDERLINE_FROM_CHROME
	void paintMisspelled(QPaintEvent *e);
#endif // !QT_SPELLCHECK_UNDERLINE_FROM_CHROME

	void mousePressEventInner(QMouseEvent *e);
	void mouseReleaseEventInner(QMouseEvent *e);
	void mouseMoveEventInner(QMouseEvent *e);
	void leaveEventInner(QEvent *e);

	struct LinkRange {
		EntityLinkData data;
		int from = 0;
		int till = 0;

		explicit operator bool() const {
			return (data.type != EntityType::Invalid);
		}
		friend inline bool operator==(
			const LinkRange &,
			const LinkRange &) = default;
	};
	struct LinkCache {
		int revision = -1;
		QString tag;
		LinkRange tagLink;
		bool tagOpenable = false;
		int parsedBlock = -1;
		std::vector<LinkRange> parsed;
		std::vector<std::optional<bool>> parsedOpenable;
	};
	[[nodiscard]] int lookupActionQuoteId(QPoint point) const;
	[[nodiscard]] LinkRange lookupLink(QPoint point);
	[[nodiscard]] LinkRange lookupTagLink(
		const QTextBlock &block,
		int position,
		QStringView link);
	[[nodiscard]] LinkRange lookupParsedLink(
		const QTextBlock &block,
		int position);
	[[nodiscard]] LinkRange computeTagLink(
		const QTextBlock &block,
		int position,
		const QString &link) const;
	[[nodiscard]] std::vector<LinkRange> computeParsedLinks(
		const QTextBlock &block) const;
	void updateSelectedLink(QPoint point, Qt::KeyboardModifiers modifiers);
	void setSelectedLink(LinkRange link);
	void refreshSelectedLink();
	void updateCursorShape();
	[[nodiscard]] std::vector<QRect> linkRects(const LinkRange &link) const;
	void startLinkRipple(QPoint point);
	void paintLinkRipple();
	void startLinkDrag();

	QMimeData *createMimeDataFromSelectionInner() const;
	bool canInsertFromMimeDataInner(const QMimeData *source) const;
	void insertFromMimeDataInner(const QMimeData *source);
	TextWithTags getTextWithTagsSelected() const;

	void documentContentsChanged(
		int position,
		int charsRemoved,
		int charsAdded);
	void focusInner();

	struct ReplacedObject {
		int position = 0;
		int offset = 0;
		int length = 0;
	};

	// "start" and "end" are in coordinates of text where emoji are replaced
	// by ObjectReplacementCharacter. If "end" = -1 means get text till the end.
	[[nodiscard]] QString getTextPart(
		int start,
		int end,
		TagList &outTagsList,
		bool &outTagsChanged,
		std::vector<MarkdownTag> *outMarkdownTags = nullptr,
		std::vector<ReplacedObject> *outReplacedObjects = nullptr) const;

	// After any characters added we must postprocess them. This includes:
	// 1. Replacing font family to semibold for ~ characters, if we used Open Sans 13px.
	// 2. Replacing font family from semibold for all non-~ characters, if we used ...
	// 3. Replacing emoji code sequences by ObjectReplacementCharacters with emoji pics.
	// 4. Interrupting tags in which the text was inserted by any char except a letter.
	// 5. Applying tags from "_insertedTags" in case we pasted text with tags, not just text.
	// Rule 4 applies only if we inserted chars not in the middle of a tag (but at the end).
	void processFormatting(int changedPosition, int changedEnd, bool exact);

	void chopByMaxLength(int insertPosition, int insertLength);
	void performUndoRedo(bool redo);

	bool processMarkdownReplaces(const QString &appended);
	//bool processMarkdownReplace(const QString &tag);
	void addMarkdownActions(not_null<QMenu*> menu, QContextMenuEvent *e);
	void addMarkdownMenuAction(
		not_null<QMenu*> menu,
		not_null<QAction*> action);
	bool handleMarkdownKey(QKeyEvent *e);

	// We don't want accidentally detach InstantReplaces map.
	// So we access it only by const reference from this method.
	const InstantReplaces &instantReplaces() const;
	void processInstantReplaces(const QString &appended);
	void applyInstantReplace(const QString &what, const QString &with);
	void processSystemTextReplaces(const QString &appended);
	void applySystemTextReplace(
		uint64 id,
		int matchLength,
		const QString &replacement);

	struct EditLinkData {
		int from = 0;
		int till = 0;
		QString link;
	};
	EditLinkData selectionEditLinkData(EditLinkSelection selection) const;
	EditLinkSelection editLinkSelection(QContextMenuEvent *e) const;
	TextWithTags prepareTextStrippingLinks(
		EditLinkSelection selection,
		EditLinkData *outData);
	void editMarkdownLink(EditLinkSelection selection);
	void editMarkdownDate(EditLinkSelection selection);
	[[nodiscard]] EditLinkItems editLinkItems() const;

	void commitInstantReplacement(
		int from,
		int till,
		const QString &with,
		const QString &customEmojiData,
		std::optional<QString> checkOriginal,
		bool checkIfInMonospace);
	bool commitMarkdownReplacement(
		int from,
		int till,
		const QString &tag,
		const QString &edge = QString());
	TextRange insertWithTags(TextRange range, TextWithTags text);
	TextRange addMarkdownTag(TextRange range, const QString &tag);
	void removeMarkdownTag(TextRange range, const QString &tag);
	void finishMarkdownTagChange(
		TextRange range,
		const TextWithTags &textWithTags,
		bool keepBlocks = false);
	bool formatAcrossBlocks(
		TextRange range,
		const TextWithTags &textWithTags,
		const QString &tag);
	void resetFormatAcrossBlocks(
		QTextCursor &cursor,
		TextRange range,
		const QTextCharFormat &clean);
	[[nodiscard]] std::optional<TextWithTags> linkLabelAcrossBlocks(
		TextRange range,
		const QString &link,
		const TextWithTags &label);
	void toggleSelectionMarkdown(const QString &tag);
	void clearSelectionMarkdown();

	bool revertFormatReplace();
	bool jumpOutOfBlockByBackspace();

	void paintSurrounding(
		QPainter &p,
		QRect clip,
		float64 errorDegree,
		float64 focusedDegree);
	void paintRoundSurrounding(
		QPainter &p,
		QRect clip,
		float64 errorDegree,
		float64 focusedDegree);
	void paintFlatSurrounding(
		QPainter &p,
		QRect clip,
		float64 errorDegree,
		float64 focusedDegree);
	void customEmojiRepaint();
	void highlightMarkdown();
	bool exitQuoteWithNewBlock(int key);

	void blockActionClicked(int quoteId);
	void editPreLanguage(int quoteId, QStringView tag);
	void toggleBlockquoteCollapsed(
		int quoteId,
		QStringView tag,
		TextRange range);
	void trippleEnterExitBlock(QTextCursor &cursor);

	const style::InputField &_st;
	std::optional<style::color> _placeholderFgOverride;
	Fn<not_null<Ui::Text::QuotePaintCache*>()> _preCache;
	Fn<not_null<Ui::Text::QuotePaintCache*>()> _blockquoteCache;

	Mode _mode = Mode::SingleLine;
	int _maxLength = -1;
	int _minHeight = -1;
	int _maxHeight = -1;

	const std::unique_ptr<Inner> _inner;
	Qt::InputMethodHints _inputMethodHints;

	Fn<bool(
		EditLinkSelection selection,
		TextWithTags text,
		QString link,
		EditLinkAction action)> _editLinkCallback;
	Fn<void(QString now, Fn<void(QString)> save)> _editLanguageCallback;
	Fn<bool(EntityLinkData link, OpenLinkAction action)> _openLinkCallback;
	TextWithTags _lastTextWithTags;
	std::vector<MarkdownTag> _lastMarkdownTags;
	bool _committingMarkdownReplacement = false;
	QString _lastPreEditText;
	std::optional<QString> _inputMethodCommit;
	mutable std::vector<TextRange> _spoilerRangesText;
	mutable std::vector<TextRange> _spoilerRangesEmoji;
	mutable std::vector<SpoilerRect> _spoilerRects;
	mutable QColor _blockquoteBg;
	std::unique_ptr<RpWidget> _spoilerOverlay;

	QMargins _additionalMargins;
	QMargins _customFontMargins;
	int _placeholderCustomFontSkip = 0;
	int _requestedDocumentTopMargin = 0;

	bool _forcePlaceholderHidden = false;
	bool _reverseMarkdownReplacement = false;
	bool _customEmojiRepaintScheduled = false;
	bool _settingDocumentMargin = false;

	// Tags list which we should apply while setText() call or insert from mime data.
	TagList _insertedTags;
	bool _insertedTagsAreFromMime = false;
	bool _insertedTagsReplace = false;

	// Override insert position and charsAdded from complex text editing
	// (like drag-n-drop in the same text edit field).
	int _realInsertPosition = -1;
	int _realCharsAdded = 0;

	Fn<QString(QStringView)> _tagMimeProcessor;
	std::unique_ptr<CustomFieldObject> _customObject;
	std::optional<QTextCursor> _formattingCursorUpdate;

	SubmitSettings _submitSettings = SubmitSettings::Enter;
	MarkdownEnabledState _markdownEnabledState;
	MarkdownSet _markdownSet = MarkdownSet::All;
	EditLinkItems _editLinkItems = EditLinkItems::LinkAndDate;
	bool _instantViewEditorTagsEnabled = false;
	bool _undoAvailable = false;
	bool _redoAvailable = false;
	bool _performingUndoRedo = false;
	bool _insertedTagsDelayClear = false;
	bool _inHeightCheck = false;

	bool _customUpDown = false;

	rpl::variable<QString> _placeholderFull;
	QString _placeholder;
	int _placeholderAfterSymbols = 0;
	Animations::Simple _a_placeholderShifted;
	bool _placeholderShifted = false;
	QPainterPath _placeholderPath;

	Animations::Simple _a_borderShown;
	int _borderAnimationStart = 0;
	Animations::Simple _a_borderOpacity;
	bool _borderVisible = false;

	Animations::Simple _a_focused;
	Animations::Simple _a_error;

	bool _focused = false;
	bool _error = false;

	bool _correcting = false;
	MimeDataHook _mimeDataHook;
	rpl::event_stream<bool> _menuShownChanges;
	base::unique_qptr<PopupMenu> _contextMenu;
	std::vector<ContextMenuHook> _contextMenuHooks;

	QTextCharFormat _defaultCharFormat;

	int _selectedActionQuoteId = 0;
	int _pressedActionQuoteId = -1;
	LinkRange _selectedLink;
	int _selectedLinkRevision = -1;
	LinkRange _pressedLink;
	QPoint _pressedLinkPoint;
	bool _pressedLinkInSelection = false;
	std::unique_ptr<RippleAnimation> _linkRipple;
	QPoint _linkRippleOrigin;
	LinkCache _linkCache;
	rpl::variable<int> _scrollTop;

	InstantReplaces _mutableInstantReplaces;
	bool _instantReplacesEnabled = true;

	struct SystemTextReplaces {
		struct PendingCheck {
			uint64 id = 0;
			QTextCursor endAnchor;
			QString textSent;
		};
		std::vector<PendingCheck> pending;
		uint64 nextId = 0;
	};
	std::unique_ptr<SystemTextReplaces> _systemTextReplaces;
	bool _systemTextReplacesEnabled = true;

	rpl::event_stream<DocumentChangeInfo> _documentContentsChanges;
	rpl::event_stream<MarkdownTag> _markdownTagApplies;

	std::vector<std::unique_ptr<QShortcut>> _markdownShortcuts;
	QShortcut _pasteShortcut;

	rpl::event_stream<bool> _focusedChanges;
	rpl::event_stream<> _heightChanges;
	rpl::event_stream<not_null<TabbedRequest*>> _tabbed;
	rpl::event_stream<> _cancelled;
	rpl::event_stream<> _changes;
	rpl::event_stream<Qt::KeyboardModifiers> _submits;

};

void PrepareFormattingOptimization(not_null<QTextDocument*> document);

[[nodiscard]] bool IsBlockTag(QStringView tag);
[[nodiscard]] bool HasBlockTag(const QTextBlock &block);

[[nodiscard]] int ComputeRealUnicodeCharactersCount(const QString &text);
[[nodiscard]] int ComputeFieldCharacterCount(not_null<InputField*> field);
[[nodiscard]] bool ShouldSubmit(
	QKeyEvent *event,
	InputSubmitSettings settings);

struct LengthLimitLabelOptions {
	RpWidget *customParent = nullptr;
	std::optional<int> customThreshold = std::nullopt;
	Fn<QPoint(QSize parent, QSize label)> customUpdatePosition;
	Fn<int()> customCharactersCount;
	int limitLabelTop = 0;
};
void AddLengthLimitLabel(
	not_null<InputField*> field,
	int limit,
	LengthLimitLabelOptions options = {});

} // namespace Ui

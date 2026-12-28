// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "base/weak_ptr.h"
#include "ui/widgets/fields/input_field.h"

class QInputMethodEvent;
class QMimeData;

namespace Ui {

// The formats come from it whole: only it knows sizes and colors.
class FieldDocumentOwner {
public:
	[[nodiscard]] virtual QTextCursor textCursor() const = 0;
	virtual void setTextCursor(const QTextCursor &cursor) = 0;
	virtual void ensureCursorVisible() = 0;

	[[nodiscard]] virtual QTextCharFormat tagFormat(
		QStringView tag) const = 0;
	[[nodiscard]] virtual QTextCharFormat clearedFormat() const = 0;
	[[nodiscard]] virtual QTextBlockFormat blockFormat(
		QStringView tag = {},
		int quoteId = -1) const = 0;
	[[nodiscard]] virtual QTextCharFormat emojiFormat(
		EmojiPtr emoji) const = 0;
	[[nodiscard]] virtual QTextCharFormat emojiFormatBeside(
		EmojiPtr emoji,
		const QTextCharFormat &format) const = 0;
	virtual void setCommonLook(QTextCharFormat &format) const = 0;

	[[nodiscard]] virtual bool hasObjects() const = 0;
	virtual void setCollapsedText(int quoteId, TextWithTags text) = 0;
	[[nodiscard]] virtual const TextWithTags &collapsedText(
		int quoteId) const = 0;
	virtual void clearObjects() = 0;

	virtual void undoRedo(bool redo) = 0;

	virtual void formattingStarted() = 0;
	virtual void formattingFinished() = 0;
	virtual void documentFormatted() = 0;

	// In this order after a change, the third only if text or tags differ.
	virtual void contentsChanging() = 0;
	virtual void spoilersRead() = 0;
	virtual void textChanged() = 0;
	virtual void contentsChanged() = 0;
	virtual void checkContentHeight() = 0;
	virtual void documentChanged(InputField::DocumentChangeInfo info) = 0;
	virtual void markdownReplaced(
		const InputField::MarkdownTag &tag) = 0;
	virtual void textActionsUpdated() = 0;

	[[nodiscard]] virtual bool canEditLink(
		InputField::EditLinkSelection selection,
		const TextWithTags &text,
		const QString &link) const = 0;
	virtual void editLanguage(
		const QString &now,
		Fn<void(QString)> save) = 0;

protected:
	~FieldDocumentOwner() = default;

};

class FieldDocument final : public base::has_weak_ptr {
public:
	using Mode = InputField::Mode;
	using TagList = InputField::TagList;
	using TextRange = InputFieldTextRange;
	using MarkdownTag = InputField::MarkdownTag;
	using HistoryAction = InputField::HistoryAction;
	using EditLinkSelection = InputField::EditLinkSelection;

	FieldDocument(
		not_null<QTextDocument*> document,
		not_null<FieldDocumentOwner*> owner,
		Mode mode,
		const TextWithTags &text);
	~FieldDocument();

	void documentContentsChanged(
		int position,
		int charsRemoved,
		int charsAdded);
	void cursorPositionChanged();
	void handleContentsChanged();

	void setMode(Mode mode);
	void setMaxLength(int length);
	void setInstantReplaces(const InstantReplaces &replaces);
	void setInstantReplacesEnabled(bool enabled);
	void setSystemTextReplacesEnabled(bool enabled);
	void setMarkdownEnabledState(MarkdownEnabledState state);
	void setInstantViewEditorTagsEnabled(bool enabled);
	void setTagMimeProcessor(Fn<QString(QStringView)> processor);
	void setDefaultFormat(const QTextCharFormat &format);

	[[nodiscard]] Mode mode() const;
	[[nodiscard]] const MarkdownEnabledState &markdownEnabledState() const;
	[[nodiscard]] bool instantViewEditorTagsEnabled() const;
	[[nodiscard]] const QTextCharFormat &defaultFormat() const;
	[[nodiscard]] const TextWithTags &textWithTags() const;
	[[nodiscard]] const std::vector<MarkdownTag> &markdownTags() const;
	[[nodiscard]] const std::vector<TextRange> &spoilersText() const;
	[[nodiscard]] const std::vector<TextRange> &spoilersEmoji() const;

	[[nodiscard]] TextWithTags getTextWithTagsPart(
		int start,
		int end = -1) const;
	[[nodiscard]] TextWithTags getTextWithTagsSelected() const;
	[[nodiscard]] TextWithTags getTextWithAppliedMarkdown(
		QStringView originalText = {}) const;

	void setTextWithTags(
		const TextWithTags &textWithTags,
		HistoryAction historyAction);
	void insertTag(const QString &text, QString tagId);
	void insertEmoji(EmojiPtr emoji);
	void insertCustomEmoji(const QString &text, const QString &link);
	void insertCustomEmojiAt(
		QTextCursor cursor,
		const QString &text,
		const QString &link);
	void insertFromMimeData(not_null<const QMimeData*> source);
	[[nodiscard]] std::unique_ptr<QMimeData> mimeDataFromSelection() const;
	void performUndoRedo(bool redo);

	void dropStarted();
	void dropFinished();

	[[nodiscard]] bool backspacePressed(Qt::KeyboardModifiers modifiers);
	void newlinePressed(QTextCursor &cursor);
	void textTyped(const QString &text);
	void forgetMarkdownReplacement();
	bool exitQuoteWithNewBlock(int key);
	[[nodiscard]] bool pasteFromInputMethod(
		not_null<QInputMethodEvent*> e,
		Fn<bool(not_null<const QMimeData*>)> canInsert,
		Fn<void(not_null<const QMimeData*>)> insert,
		Fn<void(not_null<QInputMethodEvent*>)> process);
	[[nodiscard]] bool commitInputMethod(
		not_null<QInputMethodEvent*> e,
		Fn<void(not_null<QInputMethodEvent*>)> forward);
	void inputMethodCommitting(std::optional<QString> commit);
	[[nodiscard]] bool inputMethodCommitted();
	void inputMethodStarted();
	[[nodiscard]] bool inputMethodFinished();
	void expectContentsChange();

	void commitInstantReplacement(
		int from,
		int till,
		const QString &with,
		const QString &customEmojiData);
	void commitMarkdownLinkEdit(
		EditLinkSelection selection,
		const TextWithTags &textWithTags,
		const QString &link);
	void commitMarkdownTagEdit(
		TextRange range,
		const QString &tag,
		const QString &text);
	[[nodiscard]] TextRange selectionEditMarkdownTagRange(
		TextRange selection,
		const QString &tag) const;
	[[nodiscard]] bool isMarkdownTagActive(const QString &tag) const;
	[[nodiscard]] QString selectionMarkdownTagForToggle(
		const QString &tag) const;
	void toggleCurrentMarkdownTag(const QString &tag);
	void clearCurrentMarkdown();
	void toggleSelectionMarkdown(const QString &tag);
	void clearSelectionMarkdown();

	struct EditLinkData {
		int from = 0;
		int till = 0;
		QString link;
	};
	[[nodiscard]] EditLinkData selectionEditLinkData(
		EditLinkSelection selection) const;
	[[nodiscard]] TextWithTags prepareTextStrippingLinks(
		EditLinkSelection selection,
		EditLinkData *outData);

	void blockActionClicked(int quoteId);

private:
	struct SystemTextReplaces {
		struct PendingCheck {
			uint64 id = 0;
			QTextCursor endAnchor;
			QString textSent;
		};
		std::vector<PendingCheck> pending;
		uint64 nextId = 0;
	};
	struct ContentsChange {
		[[nodiscard]] static bool Compose(
			QStringView before,
			QStringView after,
			int &position,
			int &removed,
			int &added);
	};

	// "start" and "end" are in coordinates of text where emoji are replaced
	// by ObjectReplacementCharacter. If "end" = -1 means get text till the end.
	[[nodiscard]] QString getTextPart(
		int start,
		int end,
		TagList &outTagsList,
		bool &outTagsChanged,
		std::vector<MarkdownTag> *outMarkdownTags = nullptr,
		bool *outQuoteCandidate = nullptr) const;
	// After any characters added we must postprocess them. This includes:
	// 1. Replacing font family to semibold for ~ characters, if we used Open Sans 13px.
	// 2. Replacing font family from semibold for all non-~ characters, if we used ...
	// 3. Replacing emoji code sequences by ObjectReplacementCharacters with emoji pics.
	// 4. Interrupting tags in which the text was inserted by any char except a letter.
	// 5. Applying tags from "_insertedTags" in case we pasted text with tags, not just text.
	// Rule 4 applies only if we inserted chars not in the middle of a tag (but at the end).
	void processFormatting(int changedPosition, int changedEnd, bool exact);
	void chopByMaxLength(int insertPosition, int insertLength);
	void insertEmojiAt(QTextCursor cursor, EmojiPtr emoji);

	bool processMarkdownReplaces(const QString &appended);
	void processInstantReplaces(const QString &appended);
	void applyInstantReplace(const QString &what, const QString &with);
	void processSystemTextReplaces(const QString &appended);
	void applySystemTextReplace(
		uint64 id,
		int matchLength,
		const QString &replacement);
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
	[[nodiscard]] bool revertFormatReplace();
	[[nodiscard]] bool jumpOutOfBlockByBackspace();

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

	void editPreLanguage(int quoteId, QStringView tag);
	void toggleBlockquoteCollapsed(
		int quoteId,
		QStringView tag,
		TextRange range);
	void trippleEnterExitBlock(QTextCursor &cursor);

	const not_null<QTextDocument*> _document;
	const not_null<FieldDocumentOwner*> _owner;

	Mode _mode = Mode::SingleLine;
	int _maxLength = -1;
	QTextCharFormat _defaultCharFormat;

	TextWithTags _lastTextWithTags;
	std::vector<MarkdownTag> _lastMarkdownTags;
	bool _hasQuoteCandidate = false;
	mutable std::vector<TextRange> _spoilerRangesText;
	mutable std::vector<TextRange> _spoilerRangesEmoji;

	// Tags list which we should apply while setText() call or insert from mime data.
	TagList _insertedTags;
	bool _insertedTagsAreFromMime = false;
	bool _insertedTagsReplace = false;
	bool _insertedTagsDelayClear = false;

	// Override insert position and charsAdded from complex text editing
	// (like drag-n-drop in the same text edit field).
	int _realInsertPosition = -1;
	int _realCharsAdded = 0;

	Fn<QString(QStringView)> _tagMimeProcessor;
	std::optional<QTextCursor> _formattingCursorUpdate;
	std::optional<QString> _inputMethodCommit;

	MarkdownEnabledState _markdownEnabledState;
	bool _instantViewEditorTagsEnabled = false;
	bool _committingMarkdownReplacement = false;
	bool _reverseMarkdownReplacement = false;
	bool _performingUndoRedo = false;
	bool _correcting = false;
	bool _inInputMethodEvent = false;
	bool _contentsChangePending = false;

	InstantReplaces _instantReplaces;
	bool _instantReplacesEnabled = true;
	std::unique_ptr<SystemTextReplaces> _systemTextReplaces;
	bool _systemTextReplacesEnabled = true;

};

} // namespace Ui

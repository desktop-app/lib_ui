// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/fields/field_document.h"

#include "ui/text/text.h"
#include "ui/text/text_html_tags.h"
#include "ui/widgets/fields/input_field_formats.h"
#include "ui/widgets/fields/input_field_tags.h"

#include <QtCore/QMimeData>
#include <QtGui/QTextBlock>

namespace Ui {

using namespace FieldTags;

void RemoveDocumentTags(
		not_null<FieldDocumentOwner*> owner,
		not_null<QTextDocument*> document,
		int from,
		int end) {
	auto cursor = QTextCursor(document);
	auto blocksCheckedTill = from;
	while (blocksCheckedTill < end) {
		auto block = document->findBlock(blocksCheckedTill);
		const auto till = block.position() + block.length();
		if (from <= block.position() && till <= end + 1) {
			const auto format = block.blockFormat();
			const auto id = format.property(kQuoteFormatId).toString();
			if (!id.isEmpty()) {
				cursor.setPosition(blocksCheckedTill);
				cursor.setBlockFormat(owner->blockFormat());
			}
		}
		blocksCheckedTill = till;
	}
	cursor.setPosition(from);
	cursor.setPosition(end, QTextCursor::KeepAnchor);

	cursor.mergeCharFormat(owner->clearedFormat());
}

namespace {

[[nodiscard]] QString DefaultTagMimeProcessor(QStringView mimeTag) {
	// By default drop formatting in InputField-s.
	return {};
}

void RemoveCustomEmojiTag(
		not_null<FieldDocumentOwner*> owner,
		not_null<QTextDocument*> document,
		const QString &existingTags,
		int from,
		int end) {
	auto cursor = QTextCursor(document);
	cursor.setPosition(from);
	cursor.setPosition(end, QTextCursor::KeepAnchor);

	auto format = owner->tagFormat(
		TagWithoutCustomEmoji(existingTags));
	format.setProperty(kCustomEmojiLink, QString());
	format.setProperty(kCustomEmojiId, QString());
	cursor.mergeCharFormat(format);
}

[[nodiscard]] bool IsCollapsedQuoteFragment(const QTextFragment &fragment) {
	return (fragment.charFormat().objectType() == kCollapsedQuoteFormat)
		&& (fragment.text() == kObjectReplacement);
}

[[nodiscard]] int FindCollapsedQuoteObject(const QTextBlock &block) {
	for (auto fragmentIt = block.begin(); !fragmentIt.atEnd(); ++fragmentIt) {
		auto fragment = fragmentIt.fragment();
		if (IsCollapsedQuoteFragment(fragment)) {
			return fragment.position();
		}
	}
	return -1;
}

// Returns the position of the first inserted tag or "changedEnd" value if none found.
int ProcessInsertedTags(
		not_null<FieldDocumentOwner*> owner,
		not_null<QTextDocument*> document,
		int changedPosition,
		int changedEnd,
		const TextWithTags::Tags &tags,
		bool tagsReplaceExisting,
		Fn<QString(QStringView)> processor) {
	auto firstTagStart = changedEnd;
	auto applyNoTagFrom = tagsReplaceExisting ? changedPosition : changedEnd;
	for (const auto &tag : tags) {
		int tagFrom = changedPosition + tag.offset;
		int tagTo = tagFrom + tag.length;
		accumulate_max(tagFrom, changedPosition);
		accumulate_min(tagTo, changedEnd);
		auto tagId = processor ? processor(tag.id) : tag.id;
		if (tagTo > tagFrom && !tagId.isEmpty()) {
			accumulate_min(firstTagStart, tagFrom);

			owner->formattingStarted();

			if (applyNoTagFrom < tagFrom) {
				RemoveDocumentTags(
					owner,
					document,
					applyNoTagFrom,
					tagFrom);
			}
			QTextCursor c(document);
			c.setPosition(tagFrom);
			c.setPosition(tagTo, QTextCursor::KeepAnchor);
			if (const auto block = FindBlockTag(tag.id); !block.isEmpty()) {
				c.setBlockFormat(owner->blockFormat(block));
			} else if (tagsReplaceExisting) {
				const auto block = c.block();
				const auto blockStart = block.position();
				if (blockStart >= changedPosition
					&& blockStart + block.length() - 1 <= changedEnd) {
					c.setBlockFormat(owner->blockFormat());
				}
			}
			c.mergeCharFormat(owner->tagFormat(tagId));
			applyNoTagFrom = tagTo;
		}
	}
	if (applyNoTagFrom < changedEnd) {
		RemoveDocumentTags(owner, document, applyNoTagFrom, changedEnd);
	}

	return firstTagStart;
}

// When inserting a part of text inside a tag we need to have
// a way to know if the insertion replaced the end of the tag
// or it was strictly inside (in the middle) of the tag.
bool WasInsertTillTheEndOfTag(
		QTextBlock block,
		QTextBlock::iterator fragmentIt,
		int insertionEnd) {
	const auto format = fragmentIt.fragment().charFormat();
	const auto insertTagName = format.property(kTagProperty);
	while (true) {
		for (; !fragmentIt.atEnd(); ++fragmentIt) {
			const auto fragment = fragmentIt.fragment();
			const auto position = fragment.position();
			const auto outsideInsertion = (position >= insertionEnd);
			if (outsideInsertion) {
				const auto format = fragment.charFormat();
				const auto tag = format.property(kTagProperty).toString();
				return TagWithoutCustomEmoji(tag)
					!= TagWithoutCustomEmoji(insertTagName.toString());
			}
			const auto end = position + fragment.length();
			const auto notFullFragmentInserted = (end > insertionEnd);
			if (notFullFragmentInserted) {
				return false;
			}
		}
		block = block.next();
		if (block.isValid()) {
			fragmentIt = block.begin();
		} else {
			break;
		}
	}
	// Insertion goes till the end of the text => not strictly inside a tag.
	return true;
}

struct FormattingAction {
	enum class Type {
		Invalid,
		InsertEmoji,
		InsertCustomEmoji,
		RemoveCustomEmoji,
		RemoveTag,
		RemoveNewline,
		ClearInstantReplace,
		FixLineHeight,
		FixPreTag,
		CollapseBlockquote,
		CutCollapsedBefore,
		CutCollapsedAfter,
		MakeCollapsedBlockquote,
		RemoveBlockquote,
	};

	Type type = Type::Invalid;
	EmojiPtr emoji = nullptr;
	QString existingTags;
	QString customEmojiText;
	QString customEmojiLink;
	int intervalStart = 0;
	int intervalEnd = 0;
	int quoteId = 0;
};

void InsertEmoji(
		not_null<FieldDocumentOwner*> owner,
		QTextCursor cursor,
		EmojiPtr emoji) {
	const auto currentFormat = cursor.charFormat();
	auto format = owner->emojiFormatBeside(emoji, currentFormat);
	ApplyTagFormat(format, currentFormat);
	format.setVerticalAlignment(QTextCharFormat::AlignTop);
	cursor.insertText(kObjectReplacement, format);
}

void InsertCustomEmoji(
		not_null<FieldDocumentOwner*> owner,
		QTextCursor cursor,
		const QString &text,
		const QString &link) {
	const auto currentFormat = cursor.charFormat();
	const auto unique = MakeUniqueCustomEmojiLink(link);
	auto format = QTextCharFormat();
	format.setObjectType(kCustomEmojiFormat);
	format.setProperty(kCustomEmojiText, text);
	format.setProperty(kCustomEmojiLink, unique);
	format.setProperty(kCustomEmojiId, CustomEmojiIdFromLink(link));
	format.setVerticalAlignment(QTextCharFormat::AlignTop);
	owner->setCommonLook(format);
	ApplyTagFormat(format, currentFormat);
	format.setVerticalAlignment(QTextCharFormat::AlignTop);
	format.setProperty(kTagProperty, TagWithAddedDroppingConflicts(
		format.property(kTagProperty).toString(),
		unique,
		true));
	cursor.insertText(kObjectReplacement, format);
}

} // namespace

FieldDocument::FieldDocument(
	not_null<QTextDocument*> document,
	not_null<FieldDocumentOwner*> owner,
	Mode mode,
	const TextWithTags &text)
: _document(document)
, _owner(owner)
, _mode(mode)
, _lastTextWithTags(text) {
#ifdef Q_OS_MACOS
	_systemTextReplaces = std::make_unique<SystemTextReplaces>();
#endif
}

FieldDocument::~FieldDocument() = default;

void FieldDocument::cursorPositionChanged() {
	auto cursor = _owner->textCursor();
	if (!cursor.hasSelection() && !cursor.position()) {
		cursor.setCharFormat(_defaultCharFormat);
		_owner->setTextCursor(cursor);
	}
}

void FieldDocument::setMode(Mode mode) {
	Expects(_mode == mode // Not supported.
		|| (_mode != Mode::SingleLine && mode != Mode::SingleLine));

	_mode = mode;
}

void FieldDocument::setMaxLength(int length) {
	if (_maxLength != length) {
		_maxLength = length;
		if (_maxLength > 0) {
			const auto document = _document;
			_correcting = true;
			QTextCursor(document).joinPreviousEditBlock();
			const auto guard = gsl::finally([&] {
				_correcting = false;
				QTextCursor(document).endEditBlock();
				handleContentsChanged();
			});

			auto cursor = QTextCursor(document);
			cursor.movePosition(QTextCursor::End);
			chopByMaxLength(0, cursor.position());
		}
	}
}

void FieldDocument::setInstantReplaces(const InstantReplaces &replaces) {
	_instantReplaces = replaces;
}

void FieldDocument::setInstantReplacesEnabled(bool enabled) {
	_instantReplacesEnabled = enabled;
}

void FieldDocument::setSystemTextReplacesEnabled(bool enabled) {
	_systemTextReplacesEnabled = enabled;
}

void FieldDocument::setMarkdownEnabledState(MarkdownEnabledState state) {
	if (_markdownEnabledState != state) {
		_markdownEnabledState = state;
		if (!_markdownEnabledState.typedTagsEnabled()
			&& !_markdownEnabledState.instantTagsEnabled()) {
			_lastMarkdownTags = {};
		} else {
			handleContentsChanged();
		}
	}
}

void FieldDocument::setInstantViewEditorTagsEnabled(bool enabled) {
	_instantViewEditorTagsEnabled = enabled;
}

void FieldDocument::setTagMimeProcessor(Fn<QString(QStringView)> processor) {
	_tagMimeProcessor = std::move(processor);
}

void FieldDocument::setDefaultFormat(const QTextCharFormat &format) {
	_defaultCharFormat = format;
}

InputField::Mode FieldDocument::mode() const {
	return _mode;
}

const MarkdownEnabledState &FieldDocument::markdownEnabledState() const {
	return _markdownEnabledState;
}

bool FieldDocument::instantViewEditorTagsEnabled() const {
	return _instantViewEditorTagsEnabled;
}

const QTextCharFormat &FieldDocument::defaultFormat() const {
	return _defaultCharFormat;
}

const TextWithTags &FieldDocument::textWithTags() const {
	return _lastTextWithTags;
}

auto FieldDocument::markdownTags() const -> const std::vector<MarkdownTag> & {
	return _lastMarkdownTags;
}

auto FieldDocument::spoilersText() const -> const std::vector<TextRange> & {
	return _spoilerRangesText;
}

auto FieldDocument::spoilersEmoji() const -> const std::vector<TextRange> & {
	return _spoilerRangesEmoji;
}

std::unique_ptr<QMimeData> FieldDocument::mimeDataFromSelection() const {
	auto result = TextUtilities::MimeDataFromText(getTextWithTagsSelected());
	return result ? std::move(result) : std::make_unique<QMimeData>();
}

void FieldDocument::performUndoRedo(bool redo) {
	const auto wasPerformingUndoRedo = _performingUndoRedo;
	_performingUndoRedo = true;
	const auto guard = gsl::finally([&] {
		_performingUndoRedo = wasPerformingUndoRedo;
	});
	_owner->undoRedo(redo);

	// Our contentsChange handler skips corrections while undo/redo
	// is performed, so the document layout was not yet updated when
	// the height was checked from there. Now the layout is updated.
	_owner->checkContentHeight();
}

void FieldDocument::dropStarted() {
	_insertedTagsDelayClear = true;
}

void FieldDocument::dropFinished() {
	_insertedTagsDelayClear = false;
	_insertedTags.clear();
	_realInsertPosition = -1;
}

void FieldDocument::insertEmoji(EmojiPtr emoji) {
	InsertEmoji(_owner, _owner->textCursor(), emoji);
}

void FieldDocument::insertCustomEmoji(
		const QString &text,
		const QString &link) {
	InsertCustomEmoji(_owner, _owner->textCursor(), text, link);
}

bool FieldDocument::backspacePressed(Qt::KeyboardModifiers modifiers) {
	return (!modifiers && revertFormatReplace())
		|| jumpOutOfBlockByBackspace();
}

void FieldDocument::newlinePressed(QTextCursor &cursor) {
	// Also we insert a kSoftLine instead of a block, because we want
	// newlines to belong to the same block by default (blockquotes).
	if (!cursor.hasSelection() && !HasBlockTag(cursor.block())) {
		cursor.insertText(QString(QChar(kHardLine)));
	} else {
		cursor.insertText(QString(QChar(kSoftLine)));
		trippleEnterExitBlock(cursor);
	}
}

void FieldDocument::textTyped(const QString &text) {
	if (!processMarkdownReplaces(text)) {
		processInstantReplaces(text);
	}
	processSystemTextReplaces(text);
}

void FieldDocument::forgetMarkdownReplacement() {
	_reverseMarkdownReplacement = false;
}

void FieldDocument::inputMethodCommitting(std::optional<QString> commit) {
	_inputMethodCommit = std::move(commit);
}

bool FieldDocument::inputMethodCommitted() {
	return base::take(_inputMethodCommit).has_value();
}

void FieldDocument::inputMethodStarted() {
	_inInputMethodEvent = true;
}

bool FieldDocument::inputMethodFinished() {
	_inInputMethodEvent = false;
	return base::take(_contentsChangePending);
}

void FieldDocument::expectContentsChange() {
	_contentsChangePending = true;
}

void FieldDocument::processFormatting(
		int insertPosition,
		int insertEnd,
		bool exact) {
	// First tag handling (the one we inserted text to).
	bool startTagFound = false;
	bool breakTagOnNotLetter = false;

	auto document = _document;

	// Apply inserted tags.
	const auto insertedTagsProcessor = _insertedTagsAreFromMime
		? (_tagMimeProcessor ? _tagMimeProcessor : DefaultTagMimeProcessor)
		: nullptr;
	auto breakTagOnNotLetterTill = ProcessInsertedTags(
		_owner,
		document,
		insertPosition,
		insertEnd,
		_insertedTags,
		_insertedTagsReplace,
		insertedTagsProcessor);
	const auto decodePairs = exact && (breakTagOnNotLetterTill == insertEnd);
	using ActionType = FormattingAction::Type;
	while (true) {
		FormattingAction action;

		auto blockTag = QString();
		auto checkedTill = insertPosition;
		auto fromBlock = document->findBlock(insertPosition);
		auto tillBlock = document->findBlock(insertEnd);
		if (tillBlock.isValid()) tillBlock = tillBlock.next();

		for (auto block = fromBlock; block != tillBlock; block = block.next()) {
			const auto blockFormat = block.blockFormat();
			blockTag = FindBlockTag(
				blockFormat.property(kQuoteFormatId).toString()).toString();
			if (blockTag == kTagBlockquoteCollapsed) {
				const auto id = blockFormat.property(kQuoteId).toInt();
				if (!_owner->hasObjects() || !id || block.length() == 1) {
					action.type = ActionType::RemoveBlockquote;
					action.intervalStart = block.position();
					break;
				}
				auto collapsedObjectPosition = FindCollapsedQuoteObject(block);
				if (collapsedObjectPosition < 0) {
					action.type = ActionType::CollapseBlockquote;
					action.quoteId = id;
					action.intervalStart = block.position();
					action.intervalEnd = block.position() + block.length() - 1;
					break;
				} else if (collapsedObjectPosition > block.position()) {
					action.type = ActionType::CutCollapsedBefore;
					action.quoteId = id;
					action.intervalStart = block.position();
					action.intervalEnd = collapsedObjectPosition;
					break;
				} else if (collapsedObjectPosition + 2 < block.position() + block.length()) {
					action.type = ActionType::CutCollapsedAfter;
					action.intervalStart = collapsedObjectPosition + 1;
					break;
				}
				continue;
			} else if (blockFormat.lineHeightType() != QTextBlockFormat::FixedHeight
				&& blockTag != kTagBlockquoteCollapsed) {
				action.intervalStart = block.position();
				action.type = ActionType::FixLineHeight;
				break;
			}
			for (auto fragmentIt = block.begin(); !fragmentIt.atEnd(); ++fragmentIt) {
				auto fragment = fragmentIt.fragment();
				Assert(fragment.isValid());

				const auto fragmentPosition = fragment.position();
				const auto fragmentEnd = fragmentPosition + fragment.length();
				if (insertPosition > fragmentEnd) {
					// In case insertPosition == fragmentEnd we still
					// need to fill startTagFound / breakTagOnNotLetter.
					// This can happen if we inserted a newline after
					// a text fragment with some formatting tag, like Bold.
					continue;
				}
				int changedPositionInFragment = insertPosition - fragmentPosition; // Can be negative.
				int changedEndInFragment = insertEnd - fragmentPosition;
				if (changedEndInFragment < 0) {
					break;
				}

				auto format = fragment.charFormat();
				if (!format.hasProperty(kTagProperty)) {
					action.type = ActionType::RemoveTag;
					action.intervalStart = fragmentPosition;
					action.intervalEnd = fragmentEnd;
					break;
				} else if (IsTagPre(blockTag)
					&& blockTag != format.property(kTagProperty).toString()
					&& format.objectType() != kCustomEmojiFormat) {
					action.type = ActionType::FixPreTag;
					action.intervalStart = fragmentPosition;
					action.intervalEnd = fragmentEnd;
					break;
				}
				auto fragmentText = fragment.text();
				auto *textStart = fragmentText.constData();
				auto *textEnd = textStart + fragmentText.size();

				if (_owner->hasObjects()
					&& format.objectType() == kCustomEmojiFormat) {
					auto fixedTag = QString();
					if (fragmentText == kObjectReplacement
						&& format.property(kTagProperty).toString().isEmpty()
						&& format.property(kCustomEmojiId).toULongLong()) {
						fixedTag = format.property(kCustomEmojiLink).toString();
					} else if (blockTag == kTagPre) {
						const auto fullTag = FullTag(format, blockFormat);
						if (!HasBlockTag(fullTag)) {
							// Parts sorting before the marker make JoinTag drop it.
							auto parts = TextUtilities::SplitTags(fullTag);
							parts.erase(ranges::remove_if(parts, [](QStringView part) {
								return (part < kTagPre);
							}), parts.end());
							fixedTag = TextUtilities::TagWithAdded(
								TextUtilities::JoinTag(parts),
								blockTag);
						}
					}
					if (!fixedTag.isEmpty()) {
						_owner->formattingStarted();
						auto cursor = QTextCursor(document);
						cursor.setPosition(fragmentPosition);
						cursor.setPosition(fragmentEnd, QTextCursor::KeepAnchor);
						cursor.mergeCharFormat(_owner->tagFormat(fixedTag));
					}
					if (fragmentText == kObjectReplacement) {
						checkedTill = fragmentEnd;
						continue;
					}
					action.type = ActionType::InsertCustomEmoji;
					action.intervalStart = fragmentPosition;
					action.intervalEnd = fragmentPosition
						+ fragmentText.size();
					action.customEmojiText = fragmentText;
					action.customEmojiLink = format.property(
						kCustomEmojiLink).toString();
					break;
				} else if (_owner->hasObjects()
					&& format.objectType() == kCollapsedQuoteFormat) {
					action.type = ActionType::MakeCollapsedBlockquote;
					action.quoteId = format.property(kQuoteId).toInt();
					action.intervalStart = fragmentPosition;
					action.intervalEnd = fragmentPosition + fragmentText.size();
					break;
				}

				const auto with = format.property(kInstantReplaceWithId);
				if (with.isValid()) {
					const auto string = with.toString();
					if (fragmentText != string) {
						action.type = ActionType::ClearInstantReplace;
						action.intervalStart = fragmentPosition
							+ (fragmentText.startsWith(string)
								? string.size()
								: 0);
						action.intervalEnd = fragmentPosition
							+ fragmentText.size();
						break;
					}
				}

				if (format.hasProperty(kCustomEmojiLink)
					&& !format.property(kCustomEmojiLink).toString().isEmpty()) {
					action.type = ActionType::RemoveCustomEmoji;
					action.existingTags = format.property(kTagProperty).toString();
					action.intervalStart = fragmentPosition;
					action.intervalEnd = fragmentPosition
						+ fragmentText.size();
					break;
				}
				if (!startTagFound) {
					startTagFound = true;
					auto tagName = format.property(kTagProperty).toString();
					if (!tagName.isEmpty()) {
						breakTagOnNotLetter = WasInsertTillTheEndOfTag(
							block,
							fragmentIt,
							insertEnd);
					}
				}

				auto *ch = textStart + std::max(changedPositionInFragment, 0);
				for (; ch < textEnd; ++ch) {
					const auto removeNewline = (_mode != Mode::MultiLine)
						&& IsNewline(*ch);
					if (removeNewline) {
						if (action.type == ActionType::Invalid) {
							action.type = ActionType::RemoveNewline;
							action.intervalStart = fragmentPosition + (ch - textStart);
							action.intervalEnd = action.intervalStart + 1;
						}
						break;
					}

					auto emojiLength = 0;
					if (const auto emoji = Emoji::Find(ch, textEnd, &emojiLength)) {
						// Replace emoji if no current action is prepared.
						if (action.type == ActionType::Invalid) {
							action.type = ActionType::InsertEmoji;
							action.emoji = emoji;
							action.intervalStart = fragmentPosition + (ch - textStart);
							action.intervalEnd = action.intervalStart + emojiLength;
						}
						break;
					}

					const auto surrogatePair = (ch + 1 < textEnd)
						&& ch->isHighSurrogate()
						&& (ch + 1)->isLowSurrogate();
					const auto insertedPair = surrogatePair
						&& (fragmentPosition + (ch - textStart) + 1 < insertEnd);
					if (breakTagOnNotLetter
						&& !QChar::isLetterOrNumber((decodePairs && insertedPair)
							? QChar::surrogateToUcs4(*ch, *(ch + 1))
							: ch->unicode())) {
						// Remove tag name till the end if no current action is prepared.
						if (action.type != ActionType::Invalid) {
							break;
						}
						breakTagOnNotLetter = false;
						if (fragmentPosition + (ch - textStart) < breakTagOnNotLetterTill) {
							action.type = ActionType::RemoveTag;
							action.intervalStart = fragmentPosition + (ch - textStart);
							action.intervalEnd = breakTagOnNotLetterTill;
							break;
						}
					}
					if (surrogatePair) {
						++ch;
					}
				}
				if (action.type != ActionType::Invalid) {
					break;
				}
				checkedTill = fragmentEnd;
			}
			if (action.type != ActionType::Invalid) {
				break;
			} else if (_mode != Mode::MultiLine
				&& block.next() != document->end()) {
				action.type = ActionType::RemoveNewline;
				action.intervalStart = block.next().position() - 1;
				action.intervalEnd = action.intervalStart + 1;
				break;
			} else if (breakTagOnNotLetter) {
				// In case we need to break on not letter and we didn't
				// find any non letter symbol, we found it here - a newline.
				breakTagOnNotLetter = false;
				if (checkedTill < breakTagOnNotLetterTill) {
					action.type = ActionType::RemoveTag;
					action.intervalStart = checkedTill;
					action.intervalEnd = breakTagOnNotLetterTill;
					break;
				}
			}
		}
		if (action.type != ActionType::Invalid) {
			_owner->formattingStarted();

			if (action.type == ActionType::CollapseBlockquote) {
				toggleBlockquoteCollapsed(
					action.quoteId,
					kTagBlockquote,
					{ action.intervalStart, action.intervalEnd });
				continue;
			}

			auto cursor = QTextCursor(document);
			if (action.type == ActionType::CutCollapsedBefore) {
				auto realCursor = _owner->textCursor();
				const auto wasAtEdge = !realCursor.hasSelection()
					&& realCursor.position() == action.intervalEnd;
				cursor.setPosition(action.intervalEnd);
				if (action.intervalEnd > 0
					&& IsNewline(
						document->characterAt(action.intervalEnd - 1))) {
					cursor.setPosition(
						action.intervalEnd - 1,
						QTextCursor::KeepAnchor);
					cursor.insertText(
						QString(QChar(kHardLine)),
						_defaultCharFormat);
				} else {
					cursor.insertBlock(
						_owner->blockFormat(kTagBlockquoteCollapsed, action.quoteId),
						_defaultCharFormat);
				}
				cursor.setPosition(action.intervalStart);
				cursor.setBlockFormat(_owner->blockFormat());
				if (wasAtEdge) {
					realCursor.setPosition(action.intervalEnd);
					_formattingCursorUpdate = realCursor;
				}
				continue;
			}
			cursor.setPosition(action.intervalStart);
			if (action.type == ActionType::FixLineHeight) {
				cursor.setBlockFormat(_owner->blockFormat());
				continue;
			} else if (action.type == ActionType::CutCollapsedAfter) {
				if (IsNewline(document->characterAt(action.intervalStart))) {
					cursor.setPosition(
						action.intervalStart + 1,
						QTextCursor::KeepAnchor);
					cursor.insertText(
						QString(QChar(kHardLine)),
						_defaultCharFormat);
				} else {
					cursor.insertBlock(
						_owner->blockFormat(),
						_defaultCharFormat);
					++insertEnd;
				}
				continue;
			} else if (action.type == ActionType::RemoveBlockquote) {
				cursor.setBlockFormat(_owner->blockFormat());
				continue;
			} else if (action.type == ActionType::MakeCollapsedBlockquote) {
				auto text = _owner->collapsedText(action.quoteId);
				if (text.text.isEmpty()) {
					cursor.setPosition(action.intervalEnd);
					cursor.removeSelectedText();
				} else {
					const auto blockFormat = _owner->blockFormat(kTagBlockquoteCollapsed);
					const auto id = blockFormat.property(kQuoteId).toInt();
					_owner->setCollapsedText(id, std::move(text));

					const auto format = PrepareCollapsedQuoteFormat(id);
					auto bBlock = document->findBlock(action.intervalStart);
					if (bBlock.position() != action.intervalStart) {
						cursor.insertText(QString(QChar(kHardLine)), format);
						++action.intervalStart;
						++action.intervalEnd;
					}
					cursor.setBlockFormat(blockFormat);
					cursor.setBlockCharFormat(format);
					const auto after = action.intervalEnd + 1;
					auto eBlock = document->findBlock(after);
					if (eBlock.position() != after) {
						cursor.setPosition(action.intervalEnd);
						cursor.insertBlock(
							_owner->blockFormat(),
							_defaultCharFormat);
					}
					cursor.setPosition(action.intervalStart);
					cursor.setPosition(
						action.intervalEnd,
						QTextCursor::KeepAnchor);
					cursor.setCharFormat(format);
				}
			}
			cursor.setPosition(action.intervalEnd, QTextCursor::KeepAnchor);
			if (action.type == ActionType::InsertEmoji
				|| action.type == ActionType::InsertCustomEmoji) {
				if (action.type == ActionType::InsertEmoji) {
					InsertEmoji(_owner, cursor, action.emoji);
				} else {
					InsertCustomEmoji(
						_owner,
						cursor,
						action.customEmojiText,
						action.customEmojiLink);
				}
				insertPosition = action.intervalStart + 1;
				insertEnd = insertPosition
					+ std::max(insertEnd - action.intervalEnd, 0);
				if (breakTagOnNotLetterTill > action.intervalStart) {
					breakTagOnNotLetterTill = insertPosition
						+ std::max(
							breakTagOnNotLetterTill - action.intervalEnd,
							0);
				}
			} else if (action.type == ActionType::RemoveTag) {
				RemoveDocumentTags(_owner, document, action.intervalStart, action.intervalEnd);
			} else if (action.type == ActionType::FixPreTag) {
				auto format = _owner->tagFormat(blockTag);
				if (cursor.charFormat().isImageFormat()) {
					format.setVerticalAlignment(QTextCharFormat::AlignTop);
					cursor.mergeCharFormat(format);
				} else {
					cursor.setCharFormat(format);
				}
			} else if (action.type == ActionType::RemoveCustomEmoji) {
				RemoveCustomEmojiTag(_owner, document, action.existingTags, action.intervalStart, action.intervalEnd);
			} else if (action.type == ActionType::ClearInstantReplace) {
				auto format = _defaultCharFormat;
				ApplyTagFormat(format, cursor.charFormat());
				cursor.setCharFormat(format);
			} else if (action.type == ActionType::RemoveNewline) {
				cursor.insertText(u" "_q);
				insertPosition = action.intervalStart;
			}
		} else {
			break;
		}
	}
}

void FieldDocument::documentContentsChanged(
		int position,
		int charsRemoved,
		int charsAdded) {
	if (_correcting) {
		return;
	}
	const auto rawPosition = position;
	const auto rawInserted = charsRemoved ? 0 : charsAdded;
	// In case of input method events Qt emits
	// document content change signals for a whole
	// text block where the even took place.
	// This breaks our wysiwyg markup, so we adjust
	// the parameters to match the real change.
	if (_inputMethodCommit.has_value()
		&& charsAdded > _inputMethodCommit->size()
		&& charsRemoved > 0) {
		const auto inBlockBefore = charsAdded - _inputMethodCommit->size();
		if (charsRemoved >= inBlockBefore) {
			charsAdded -= inBlockBefore;
			charsRemoved -= inBlockBefore;
			position += inBlockBefore;
		}
	}

	const auto document = _document;

	// Qt bug workaround https://bugreports.qt.io/browse/QTBUG-49062
	if (!position) {
		auto cursor = QTextCursor(document);
		cursor.movePosition(QTextCursor::End);
		if (position + charsAdded > cursor.position()) {
			const auto delta = position + charsAdded - cursor.position();
			if (charsRemoved >= delta) {
				charsAdded -= delta;
				charsRemoved -= delta;
			}
		}
	}

	const auto insertPosition = (_realInsertPosition >= 0)
		? _realInsertPosition
		: position;
	const auto insertLength = (_realInsertPosition >= 0)
		? _realCharsAdded
		: charsAdded;

	auto publish = true;
	if (!_performingUndoRedo) {
		const auto uncorrected = document->toRawText();
		_correcting = true;
		QTextCursor(document).joinPreviousEditBlock();

		const auto countBefore = document->characterCount();
		chopByMaxLength(insertPosition, insertLength);
		const auto chopped = countBefore - document->characterCount();
		const auto inserted = (_maxLength > 0)
			? (std::max(
				std::min(insertPosition + insertLength, _maxLength),
				insertPosition) - insertPosition)
			: insertLength;
		const auto exact = (rawInserted > 0) && (insertLength == rawInserted)
			&& (insertPosition == rawPosition)
			&& (rawInserted <= countBefore - 1 - rawPosition)
			&& (inserted == std::max(rawInserted - chopped, 0));
		processFormatting(insertPosition, insertPosition + inserted, exact);
		_owner->formattingFinished();
		if (document->isEmpty()) {
			_owner->textCursor().setBlockFormat(_owner->blockFormat());
		}
		_owner->documentFormatted();
		if (chopped > 0 && !insertPosition) {
			// Qt drops the first block layout for an empty change at start.
			document->markContentsDirty(0, 1);
		}
		_correcting = false;
		QTextCursor(document).endEditBlock();
		publish = ContentsChange::Compose(
			uncorrected,
			document->toRawText(),
			position,
			charsRemoved,
			charsAdded);
	}

	if (_formattingCursorUpdate) {
		_owner->setTextCursor(*base::take(_formattingCursorUpdate));
		_owner->ensureCursorVisible();
	}

	handleContentsChanged();
	if (publish) {
		_owner->documentChanged({ position, charsRemoved, charsAdded });
	}
}

void FieldDocument::chopByMaxLength(int insertPosition, int insertLength) {
	Expects(_correcting);

	if (_maxLength < 0) {
		return;
	}

	auto cursor = QTextCursor(_document);
	cursor.movePosition(QTextCursor::End);
	const auto fullSize = cursor.position();
	const auto toRemove = fullSize - _maxLength;
	if (toRemove > 0) {
		if (toRemove > insertLength) {
			if (insertLength) {
				cursor.setPosition(insertPosition);
				cursor.setPosition(
					(insertPosition + insertLength),
					QTextCursor::KeepAnchor);
				cursor.removeSelectedText();
			}
			cursor.setPosition(fullSize - (toRemove - insertLength));
			cursor.setPosition(fullSize, QTextCursor::KeepAnchor);
			cursor.removeSelectedText();
		} else {
			cursor.setPosition(
				insertPosition + (insertLength - toRemove));
			cursor.setPosition(
				insertPosition + insertLength,
				QTextCursor::KeepAnchor);
			cursor.removeSelectedText();
		}
	}
}

void FieldDocument::setTextWithTags(
		const TextWithTags &textWithTags,
		HistoryAction historyAction) {
	auto prepared = PrepareForInsert(textWithTags);
	_insertedTags = prepared.tags;
	_insertedTagsAreFromMime = false;
	_realInsertPosition = 0;
	_realCharsAdded = prepared.text.size();
	// The whole text is replaced, so old block formats (quotes) must not survive.
	_insertedTagsReplace = true;
	const auto document = _document;
	auto cursor = QTextCursor(document);
	if (historyAction == HistoryAction::Clear) {
		document->setUndoRedoEnabled(false);
		_owner->clearObjects();
		cursor.beginEditBlock();
	} else if (historyAction == HistoryAction::MergeEntry) {
		cursor.joinPreviousEditBlock();
	} else {
		cursor.beginEditBlock();
	}
	cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
	cursor.insertText(prepared.text, _defaultCharFormat);
	cursor.movePosition(QTextCursor::End);
	cursor.endEditBlock();
	if (historyAction == HistoryAction::Clear) {
		document->setUndoRedoEnabled(true);
	}
	_insertedTagsReplace = false;
	_insertedTags.clear();
	_realInsertPosition = -1;
}

void FieldDocument::insertTag(const QString &text, QString tagId) {
	auto cursor = _owner->textCursor();
	const auto position = cursor.position();

	const auto document = _document;
	auto block = document->findBlock(position);
	for (auto iter = block.begin(); !iter.atEnd(); ++iter) {
		auto fragment = iter.fragment();
		Assert(fragment.isValid());

		const auto fragmentPosition = fragment.position();
		const auto fragmentEnd = (fragmentPosition + fragment.length());
		if (fragmentPosition >= position || fragmentEnd < position) {
			continue;
		}

		const auto format = fragment.charFormat();
		if (format.isImageFormat()) {
			continue;
		}

		auto mentionInCommand = false;
		const auto fragmentText = fragment.text();
		for (auto i = position - fragmentPosition; i > 0; --i) {
			const auto previous = fragmentText[i - 1];
			if (previous == '@' || previous == '#' || previous == '/') {
				if ((i == position - fragmentPosition
					|| (previous == '/' || previous == '@'
						? fragmentText[i].isLetterOrNumber()
						: fragmentText[i].isLetter())
					|| previous == '#') &&
					(i < 2 || !(fragmentText[i - 2].isLetterOrNumber()
						|| fragmentText[i - 2] == '_'))) {
					cursor.setPosition(fragmentPosition + i - 1);
					auto till = fragmentPosition + i;
					for (; (till < fragmentEnd && till < position); ++till) {
						const auto ch = fragmentText[till - fragmentPosition];
						if (!ch.isLetterOrNumber() && ch != '_' && ch != '@') {
							break;
						}
					}
					if (till < fragmentEnd
						&& fragmentText[till - fragmentPosition] == ' ') {
						++till;
					}
					cursor.setPosition(till, QTextCursor::KeepAnchor);
					break;
				} else if ((i == position - fragmentPosition
					|| fragmentText[i].isLetterOrNumber())
					&& fragmentText[i - 1] == '@'
					&& (i > 2)
					&& (fragmentText[i - 2].isLetterOrNumber()
						|| fragmentText[i - 2] == '_')
					&& !mentionInCommand) {
					mentionInCommand = true;
					--i;
					continue;
				}
				break;
			}
			if (position - fragmentPosition - i > 127
				|| (!mentionInCommand
					&& (position - fragmentPosition - i > 63))
				|| (!fragmentText[i - 1].isLetterOrNumber()
					&& fragmentText[i - 1] != '_')) {
				break;
			}
		}
		break;
	}
	if (tagId.isEmpty()) {
		cursor.insertText(text + ' ', _defaultCharFormat);
	} else {
		_insertedTags.clear();
		_insertedTags.push_back({ 0, int(text.size()), tagId });
		_insertedTagsAreFromMime = false;
		cursor.insertText(text + ' ');
		_insertedTags.clear();
	}
}

auto FieldDocument::insertWithTags(TextRange range, TextWithTags text)
-> TextRange {
	text = ShiftLeftBlockTag(std::move(text));
	text = ShiftRightBlockTag(std::move(text));
	if (text.empty() || text.tags.isEmpty()) {
		finishMarkdownTagChange(range, PrepareForInsert(std::move(text)));
		return range;
	}
	auto result = range;
	const auto firstTag = text.tags.front();
	const auto lastTag = text.tags.back();
	const auto textLength = int(text.text.size());
	const auto adjustLeft = !firstTag.offset && HasBlockTag(firstTag.id);
	const auto adjustRight = (lastTag.offset + lastTag.length >= textLength)
		&& HasBlockTag(lastTag.id);
	auto cursor = QTextCursor(_document);
	cursor.movePosition(QTextCursor::End);
	const auto fullLength = cursor.position();
	const auto goodLeft = !adjustLeft
		|| !range.from
		|| (_document->findBlock(range.from).position() == range.from);
	const auto goodRight = !adjustRight
		|| (range.till >= fullLength)
		|| (_document->findBlock(range.till + 1).position()
			== range.till + 1);
	const auto leftEdge = goodLeft
		? TextWithTags()
		: getTextWithTagsPart(range.from - 1, range.from);
	const auto rightEdge = goodRight
		? TextWithTags()
		: getTextWithTagsPart(range.till, range.till + 1);
	const auto extendLeft = !leftEdge.empty()
		&& IsNewline(leftEdge.text.back());
	const auto extendRight = !rightEdge.empty()
		&& IsNewline(rightEdge.text.front());
	if (!goodLeft) {
		text.text.insert(0, kHardLine);
		for (auto &tag : text.tags) {
			++tag.offset;
		}
		if (extendLeft) {
			--range.from;
		} else {
			++result.from;
			++result.till;
		}
	}
	if (!goodRight) {
		text.text.push_back(kHardLine);
		if (extendRight) {
			++range.till;
		}
	}
	finishMarkdownTagChange(range, PrepareForInsert(std::move(text)));
	return result;
}

void FieldDocument::finishMarkdownTagChange(
		TextRange range,
		const TextWithTags &textWithTags,
		bool keepBlocks) {
	auto cursor = _owner->textCursor();
	cursor.beginEditBlock();
	cursor.setPosition(range.from);
	cursor.setPosition(range.till, QTextCursor::KeepAnchor);
	_insertedTags = textWithTags.tags;
	_realInsertPosition = range.from;
	_realCharsAdded = textWithTags.text.size();
	if (keepBlocks) {
		const auto clean = _owner->tagFormat(QString());
		resetFormatAcrossBlocks(cursor, range, clean);
	} else {
		cursor.insertText(textWithTags.text);
	}

	cursor.setCharFormat(_defaultCharFormat);
	cursor.endEditBlock();

	if (!_insertedTagsDelayClear) {
		_insertedTags.clear();
		_realInsertPosition = -1;
	}

	_owner->setTextCursor(cursor);
}

void FieldDocument::insertFromMimeData(
		not_null<const QMimeData*> source) {
	const auto text = [&] {
		const auto textMime = TextUtilities::TagsTextMimeType();
		const auto tagsMime = TextUtilities::TagsMimeType();
		const auto modifiers = QGuiApplication::keyboardModifiers();
		const auto plain = (modifiers & Qt::ControlModifier)
			&& (modifiers & Qt::ShiftModifier);
		const auto plainText = [&] {
			_insertedTags.clear();
			_insertedTagsAreFromMime = false;

			auto result = source->text();
			return result.replace(u"\r\n"_q, u"\n"_q);
		};
		if (plain) {
			return plainText();
		}
		if (source->hasFormat(textMime) && source->hasFormat(tagsMime)) {
			auto result = QString::fromUtf8(source->data(textMime));
			_insertedTags = TextUtilities::DeserializeTags(
				source->data(tagsMime),
				result.size());
			_insertedTagsAreFromMime = true;
			return result;
		}
		if (source->hasHtml() && !_markdownEnabledState.disabled()) {
			if (auto parsed = TextUtilities::TextWithTagsFromHtml(
					source->html(),
					_instantViewEditorTagsEnabled)) {
				if (!HtmlTextMatchesPlainTextStart(
						parsed->text,
						source->text())) {
					return plainText();
				}
				TrimFullCoverageTags(*parsed);
				if (parsed->tags.isEmpty()) {
					return plainText();
				}
				_insertedTags = std::move(parsed->tags);
				_insertedTagsAreFromMime = false;
				return std::move(parsed->text);
			}
		}
		return plainText();
	}();
	auto cursor = _owner->textCursor();
	if (!text.isEmpty()) {
		insertWithTags(
			{ cursor.selectionStart(), cursor.selectionEnd() },
			{ text, _insertedTags });
	}
	_owner->ensureCursorVisible();
	if (!_insertedTagsDelayClear) {
		_insertedTags.clear();
	}
}

} // namespace Ui

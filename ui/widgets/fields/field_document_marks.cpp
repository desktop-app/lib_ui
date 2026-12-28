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

#include <QtGui/QTextBlock>

namespace Ui {

using namespace FieldTags;

namespace {

[[nodiscard]] QTextBlock FindBlock(
		not_null<QTextDocument*> document,
		int id) {
	auto block = document->firstBlock();
	for (; block.isValid(); block = block.next()) {
		if (block.blockFormat().property(kQuoteId).toInt() == id) {
			return block;
		}
	}
	return QTextBlock();
}

[[nodiscard]] TextWithTags WrapInQuote(
		TextWithTags text,
		const QString &blockTag) {
	auto from = 0, till = int(text.text.size());
	for (auto i = text.tags.begin(); from < till;) {
		if (i == text.tags.end()) {
			if (from < till) {
				text.tags.push_back({ from, till - from, blockTag });
			}
			break;
		} else if (i->offset > from) {
			i = text.tags.insert(
				i,
				{ from, i->offset - from, blockTag });
			++i;
		}
		i->id = TextUtilities::TagWithAdded(i->id, blockTag);
		from = i->offset + i->length;
		++i;
	}
	return text;
}

struct FragmentState {
	not_null<const QTextDocument*> document;
	QTextBlock block;
	QTextBlock::iterator i;
};

[[nodiscard]] FragmentState FragmentStateAt(
		not_null<const QTextDocument*> document,
		int position) {
	auto state = FragmentState{ document, document->findBlock(position) };
	if (state.block != document->end()) {
		state.i = state.block.begin();
	}
	return state;
}

bool SkipInvalidFragments(FragmentState &state) {
	const auto document = state.document;
	if (state.block == document->end()) {
		return false;
	}
	while (state.i.atEnd()) {
		state.block = state.block.next();
		if (state.block == document->end()) {
			return false;
		}
		state.i = state.block.begin();
	}
	return true;
}

void MoveToNextFragment(FragmentState &state) {
	const auto document = state.document;
	Expects(state.block != document->end());
	Expects(!state.i.atEnd());

	++state.i;
}

bool MoveToPreviousFragment(FragmentState &state) {
	const auto document = state.document;
	Expects(state.block != document->end());
	Expects(!state.i.atEnd());

	while (state.i == state.block.begin()) {
		if (state.block == document->begin()) {
			state.block = document->end();
			return false;
		}
		state.block = state.block.previous();
		state.i = state.block.end();
	}
	--state.i;
	return true;
}

[[nodiscard]] int FragmentStart(const FragmentState &state) {
	return state.i.fragment().position();
}

[[nodiscard]] int FragmentEnd(const FragmentState &state) {
	const auto fragment = state.i.fragment();
	return fragment.position() + fragment.length();
}

} // namespace

auto FieldDocument::addMarkdownTag(TextRange range, const QString &tag)
-> TextRange {
	auto current = getTextWithTagsPart(range.from, range.till);
	auto filled = 0;
	auto tags = TextWithTags::Tags();
	if (!TextUtilities::IsSeparateTag(tag)) {
		for (auto existing : current.tags) {
			if (existing.offset > filled) {
				tags.push_back({ filled, existing.offset - filled, tag });
			}
			existing.id = TagWithAddedDroppingConflicts(
				existing.id,
				tag,
				_instantViewEditorTagsEnabled);
			tags.push_back(std::move(existing));
			filled = existing.offset + existing.length;
		}
	}
	if (filled < current.text.size()) {
		tags.push_back({ filled, int(current.text.size()) - filled, tag });
	}
	current.tags = TextUtilities::SimplifyTags(std::move(tags));
	const auto result = formatAcrossBlocks(range, current, tag)
		? range
		: insertWithTags(range, std::move(current));

	// Fire the tag to the spellchecker.
	_owner->markdownReplaced(
		{ result.from, result.till, -1, -1, false, tag });

	return result;
}

void FieldDocument::removeMarkdownTag(TextRange range, const QString &tag) {
	auto current = getTextWithTagsPart(range.from, range.till);

	auto tags = TagList();
	for (const auto &existing : current.tags) {
		const auto id = TextUtilities::TagWithRemoved(existing.id, tag);
		const auto additional = (tag == kTagPre)
			? kTagCode
			: (tag == kTagCode)
			? kTagPre
			: QString();
		const auto removeBlock = (IsTagPre(tag) || tag == kTagCode)
			&& IsTagPre(FindBlockTag(id));
		const auto use = removeBlock
			? WithBlockTagRemoved(id)
			: additional.isEmpty()
			? id
			: TextUtilities::TagWithRemoved(id, additional);
		if (!use.isEmpty()) {
			tags.push_back({ existing.offset, existing.length, use });
		}
	}
	current.tags = std::move(tags);

	if (formatAcrossBlocks(range, current, tag)) {
		return;
	}
	_insertedTagsReplace = true;
	finishMarkdownTagChange(range, PrepareForInsert(std::move(current)));
	_insertedTagsReplace = false;
}

auto FieldDocument::selectionEditLinkData(EditLinkSelection selection) const
-> EditLinkData {
	const auto position = (selection.from == selection.till
		&& selection.from > 0)
		? (selection.from - 1)
		: selection.from;
	const auto link = [&] {
		return (position != selection.till)
			? CheckFullTextTag(
				getTextWithTagsPart(position, selection.till),
				kTagCheckLinkMeta,
				_instantViewEditorTagsEnabled)
			: QString();
	}();
	const auto simple = EditLinkData{
		selection.from,
		selection.till,
		QString()
	};
	if (!_owner->canEditLink(selection, {}, link)) {
		return simple;
	}
	Assert(!link.isEmpty());

	const auto stateTag = [&](const FragmentState &state) {
		const auto format = state.i.fragment().charFormat();
		return format.property(kTagProperty).toString();
	};
	const auto stateTagHasLink = [&](const FragmentState &state) {
		const auto tag = stateTag(state);
		return (tag == link)
			|| TextUtilities::SplitTags(tag).contains(QStringView(link));
	};
	auto state = FragmentStateAt(_document, position);
	for (; SkipInvalidFragments(state); MoveToNextFragment(state)) {
		const auto fragmentStart = FragmentStart(state);
		const auto fragmentEnd = FragmentEnd(state);
		if (fragmentEnd <= position) {
			continue;
		} else if (fragmentStart >= selection.till) {
			break;
		}
		if (stateTagHasLink(state)) {
			auto start = fragmentStart;
			auto finish = fragmentEnd;
			auto copy = state;
			while (MoveToPreviousFragment(copy) && stateTagHasLink(copy)) {
				start = FragmentStart(copy);
			}
			while (SkipInvalidFragments(state) && stateTagHasLink(state)) {
				finish = FragmentEnd(state);
				MoveToNextFragment(state);
			}
			return { start, finish, link };
		}
	}
	return simple;
}

InputFieldTextRange FieldDocument::selectionEditMarkdownTagRange(
		InputFieldTextRange selection,
		const QString &tag) const {
	if (tag.isEmpty() || !selection.empty()) {
		return selection;
	}
	const auto position = (selection.from > 0)
		? (selection.from - 1)
		: selection.from;

	const auto stateTagHasMatch = [&](const FragmentState &state) {
		const auto format = state.i.fragment().charFormat();
		return TextUtilities::SplitTags(
			format.property(kTagProperty).toString()).contains(tag);
	};
	auto state = FragmentStateAt(_document, position);
	for (; SkipInvalidFragments(state); MoveToNextFragment(state)) {
		const auto fragmentStart = FragmentStart(state);
		const auto fragmentEnd = FragmentEnd(state);
		if (fragmentEnd <= position) {
			continue;
		} else if (fragmentStart > position) {
			break;
		}
		if (stateTagHasMatch(state)) {
			auto from = fragmentStart;
			auto till = fragmentEnd;
			auto copy = state;
			while (MoveToPreviousFragment(copy) && stateTagHasMatch(copy)) {
				from = FragmentStart(copy);
			}
			while (SkipInvalidFragments(state) && stateTagHasMatch(state)) {
				till = FragmentEnd(state);
				MoveToNextFragment(state);
			}
			return { from, till };
		}
		break;
	}
	return selection;
}

TextWithTags FieldDocument::prepareTextStrippingLinks(
		EditLinkSelection selection,
		EditLinkData *outData) {
	const auto data = selectionEditLinkData(selection);
	if (outData) {
		*outData = data;
	}
	auto text = getTextWithTagsPart(data.from, data.till);
	for (auto i = text.tags.begin(); i != text.tags.end();) {
		auto all = TextUtilities::SplitTags(i->id);
		for (auto j = all.begin(); j != all.end();) {
			if (IsEditableLinkTag(*j, _instantViewEditorTagsEnabled)) {
				j = all.erase(j);
			} else {
				++j;
			}
		}
		if (all.empty()) {
			i = text.tags.erase(i);
		} else {
			i->id = TextUtilities::JoinTag(all);
			++i;
		}
	}
	return text;
}

void FieldDocument::commitMarkdownLinkEdit(
		EditLinkSelection selection,
		const TextWithTags &textWithTags,
		const QString &link) {
	if (textWithTags.text.isEmpty()
		|| !IsEditableLinkTag(link, _instantViewEditorTagsEnabled)) {
		return;
	}
	const auto editData = selectionEditLinkData(selection);
	const auto range = TextRange{ editData.from, editData.till };
	const auto kept = linkLabelAcrossBlocks(range, link, textWithTags);
	auto prepared = kept ? *kept : PrepareForInsert(textWithTags);
	{
		auto from = 0;
		const auto till = int(prepared.text.size());
		auto &tags = prepared.tags;
		auto i = tags.begin();
		while (from < till) {
			while (i != tags.end() && i->offset <= from) {
				const auto id = _instantViewEditorTagsEnabled
					? TagWithoutInstantViewMath(i->id)
					: i->id;
				auto all = TextUtilities::SplitTags(id);
				auto j = all.begin();
				for (; j != all.end(); ++j) {
					if (IsEditableLinkTag(
							*j,
							_instantViewEditorTagsEnabled)) {
						*j = link;
						break;
					}
				}
				if (j == all.end()) {
					all.push_back(link);
				}
				i->id = TextUtilities::JoinTag(all);
				from = i->offset + i->length;
				++i;
			}
			const auto tagFrom = (i == tags.end())
				? till
				: i->offset;
			if (from < tagFrom) {
				i = tags.insert(i, { from, tagFrom - from, link });
				from = tagFrom;
				++i;
			}
		}
	}
	_insertedTagsAreFromMime = false;
	if (kept) {
		_reverseMarkdownReplacement = false;
		finishMarkdownTagChange(range, prepared, true);
		return;
	}
	_insertedTags = prepared.tags;

	auto cursor = _owner->textCursor();
	cursor.setPosition(editData.from);
	cursor.setPosition(editData.till, QTextCursor::KeepAnchor);
	auto format = _defaultCharFormat;
	const auto text = prepared.text;
	cursor.insertText(
		(editData.from == editData.till) ? (text + QChar(' ')) : text,
		_defaultCharFormat);
	_insertedTags.clear();

	_reverseMarkdownReplacement = false;
	_correcting = true;
	cursor.joinPreviousEditBlock();
	cursor.setCharFormat(_defaultCharFormat);
	cursor.endEditBlock();
	_owner->setTextCursor(cursor);
	_correcting = false;
}

void FieldDocument::commitMarkdownTagEdit(
		InputFieldTextRange range,
		const QString &tag,
		const QString &text) {
	if (tag.isEmpty() || text.isEmpty()) {
		return;
	}
	_reverseMarkdownReplacement = false;
	_insertedTagsAreFromMime = false;
	finishMarkdownTagChange(TextRange{
		range.from,
		range.till,
	}, PrepareForInsert(TextWithTags{
		.text = text,
		.tags = { TextWithTags::Tag{
			.offset = 0,
			.length = int(text.size()),
			.id = tag,
		} },
	}));
}

bool FieldDocument::isMarkdownTagActive(const QString &tag) const {
	if (tag.isEmpty()) {
		return false;
	}
	const auto cursor = _owner->textCursor();
	if (cursor.hasSelection()) {
		return HasFullTextTag(getTextWithTagsSelected(), tag);
	}
	return TextUtilities::SplitTags(TagWithoutCustomEmoji(
		cursor.charFormat().property(kTagProperty).toString())).contains(tag);
}

QString FieldDocument::selectionMarkdownTagForToggle(const QString &tag) const {
	const auto cursor = _owner->textCursor();
	auto from = cursor.selectionStart();
	auto till = cursor.selectionEnd();
	if (from >= till) {
		return QString();
	}
	if (_document->characterAt(from) == kHardLine) {
		++from;
	}
	if (_document->characterAt(till - 1) == kHardLine) {
		--till;
	}
	if (from >= till) {
		return QString();
	}
	if (tag != kTagCode) {
		return tag;
	}
	const auto leftForBlock = [&] {
		if (from <= 0) {
			return true;
		}
		const auto text = getTextWithTagsPart(
			from - 1,
			from + 1
		).text;
		return text.isEmpty()
			|| IsNewline(text[0])
			|| IsNewline(text[text.size() - 1]);
	}();
	const auto rightForBlock = [&] {
		auto cursor = _owner->textCursor();
		cursor.movePosition(QTextCursor::End);
		if (till >= cursor.position()) {
			return true;
		}
		const auto text = getTextWithTagsPart(
			till - 1,
			till + 1
		).text;
		return text.isEmpty()
			|| IsNewline(text[0])
			|| IsNewline(text[text.size() - 1]);
	}();
	const auto singleLine = [&] {
		for (auto position = from; position != till; ++position) {
			if (IsNewline(_document->characterAt(position))) {
				return false;
			}
		}
		return true;
	};
	return (leftForBlock && rightForBlock && !singleLine())
		? kTagPre
		: kTagCode;
}

void FieldDocument::toggleCurrentMarkdownTag(const QString &tag) {
	if (tag.isEmpty()) {
		return;
	}
	_reverseMarkdownReplacement = false;
	_insertedTagsAreFromMime = false;
	const auto cursor = _owner->textCursor();
	if (cursor.hasSelection()) {
		toggleSelectionMarkdown(tag);
		_owner->textActionsUpdated();
		return;
	}
	const auto currentTag = TagWithoutCustomEmoji(
		cursor.charFormat().property(kTagProperty).toString());
	const auto updatedTag = isMarkdownTagActive(tag)
		? TextUtilities::TagWithRemoved(currentTag, tag)
		: TagWithAddedDroppingConflicts(
			currentTag,
			tag,
			_instantViewEditorTagsEnabled);
	auto format = _defaultCharFormat;
	format.merge(_owner->tagFormat(updatedTag));
	_defaultCharFormat = format;
	auto updatedCursor = cursor;
	updatedCursor.setCharFormat(format);
	_owner->setTextCursor(updatedCursor);
	_owner->textActionsUpdated();
}

void FieldDocument::clearCurrentMarkdown() {
	_reverseMarkdownReplacement = false;
	_insertedTagsAreFromMime = false;
	const auto cursor = _owner->textCursor();
	if (cursor.hasSelection()) {
		clearSelectionMarkdown();
		_owner->textActionsUpdated();
		return;
	}
	auto format = _defaultCharFormat;
	format.merge(_owner->tagFormat(QString()));
	_defaultCharFormat = format;
	auto updatedCursor = cursor;
	updatedCursor.setCharFormat(format);
	_owner->setTextCursor(updatedCursor);
	_owner->textActionsUpdated();
}

void FieldDocument::toggleSelectionMarkdown(const QString &tag) {
	_reverseMarkdownReplacement = false;
	_insertedTagsAreFromMime = false;
	const auto cursor = _owner->textCursor();
	auto position = cursor.position();
	auto from = cursor.selectionStart();
	auto till = cursor.selectionEnd();
	if (from >= till) {
		return;
	}
	if (_document->characterAt(from) == kHardLine) {
		++from;
	}
	if (_document->characterAt(till - 1) == kHardLine) {
		--till;
	}
	auto range = TextRange{ from, till };
	if (tag.isEmpty()) {
		RemoveDocumentTags(_owner, _document, from, till);
	} else {
		const auto useTag = selectionMarkdownTagForToggle(tag);
		if (useTag.isEmpty()) {
			return;
		} else if (HasFullTextTag(getTextWithTagsSelected(), useTag)) {
			removeMarkdownTag(range, useTag);
		} else {
			range = addMarkdownTag(range, useTag);
		}
	}
	auto restorePosition = _owner->textCursor();
	restorePosition.setPosition(
		(position == till) ? range.from : range.till);
	restorePosition.setPosition(
		(position == till) ? range.till : range.from,
		QTextCursor::KeepAnchor);
	_owner->setTextCursor(restorePosition);
}

void FieldDocument::clearSelectionMarkdown() {
	toggleSelectionMarkdown(QString());
}

void FieldDocument::editPreLanguage(int quoteId, QStringView tag) {
	Expects(IsTagPre(tag));

	const auto apply = crl::guard(this, [=](QString language) {
		auto block = FindBlock(_document, quoteId);
		if (block.isValid()) {
			const auto id = kTagPre + language;
			const auto blockFormat = _owner->blockFormat(id);
			auto tags = TagAccumulator(_insertedTags);
			for (auto i = block.begin(); !i.atEnd(); ++i) {
				const auto format = i.fragment().charFormat();
				const auto custom = (format.objectType() == kCustomEmojiFormat);
				tags.feed(
					custom ? FullTag(format, blockFormat) : id,
					i.fragment().position() - block.position());
			}
			tags.feed(QString(), block.length() - 1);
			tags.finish();
			_insertedTagsAreFromMime = false;
			_realInsertPosition = block.position();
			_realCharsAdded = block.length() - 1;
			QTextCursor(block).setBlockFormat(blockFormat);
			_insertedTags.clear();
			_realInsertPosition = -1;
		}
	});
	_owner->editLanguage(tag.mid(kTagPre.size()).toString(), apply);
}

void FieldDocument::trippleEnterExitBlock(QTextCursor &cursor) {
	const auto block = cursor.block();
	if (!HasBlockTag(block)) {
		return;
	}
	const auto document = cursor.document();
	const auto position = cursor.position();
	const auto blockFrom = block.position();
	const auto blockTill = blockFrom + block.length();
	if (blockTill - blockFrom <= 3
		|| (position != blockFrom + 3 && position != blockTill - 1)) {
		return;
	} else if (document->characterAt(position - 1) != kSoftLine
		|| document->characterAt(position - 2) != kSoftLine
		|| document->characterAt(position - 3) != kSoftLine) {
		return;
	}
	const auto before = (position == blockFrom + 3);
	cursor.setPosition(position - 3, QTextCursor::KeepAnchor);
	cursor.insertText(
		QString(QChar(kHardLine)),
		before ? cursor.charFormat() : _defaultCharFormat);
	if (before) {
		cursor.setPosition(cursor.position() - 1);
	}
	cursor.setBlockFormat(_owner->blockFormat());
	if (before) {
		_owner->setTextCursor(cursor);
	}
}

void FieldDocument::toggleBlockquoteCollapsed(
		int quoteId,
		QStringView tag,
		TextRange range) {
	if (!_owner->hasObjects()) {
		return;
	}
	const auto collapsed = (tag == kTagBlockquoteCollapsed);
	auto text = getTextWithTagsPart(range.from, range.till);
	for (auto i = text.tags.begin(); i != text.tags.end();) {
		auto without = WithBlockTagRemoved(i->id);
		if (without.isEmpty()) {
			i = text.tags.erase(i);
		} else {
			i->id = std::move(without);
			++i;
		}
	}
	if (!collapsed) {
		_owner->setCollapsedText(quoteId, std::move(text));
	}
	_insertedTagsDelayClear = true;
	const auto now = collapsed ? kTagBlockquote : kTagBlockquoteCollapsed;
	auto cursor = QTextCursor(_document);
	cursor.beginEditBlock();
	cursor.setPosition(range.from);
	cursor.setPosition(range.till, QTextCursor::KeepAnchor);
	cursor.removeSelectedText();
	cursor.setBlockFormat(_owner->blockFormat(now, quoteId));
	if (collapsed) {
		insertWithTags(
			{ range.from, range.from },
			WrapInQuote(std::move(text), kTagBlockquote));
	} else {
		cursor.insertText(
			kObjectReplacement,
			PrepareCollapsedQuoteFormat(quoteId));
		const auto now = cursor.position();
		cursor.movePosition(QTextCursor::End);
		if (cursor.position() == now) {
			cursor.insertBlock(_owner->blockFormat(), _defaultCharFormat);
		} else {
			cursor.setPosition(now + 1);
		}
	}
	cursor.endEditBlock();

	_insertedTagsDelayClear = false;
	_insertedTags.clear();
	_realInsertPosition = -1;

	_owner->setTextCursor(cursor);
}

void FieldDocument::blockActionClicked(int quoteId) {
	auto block = FindBlock(_document, quoteId);
	const auto format = block.blockFormat();
	const auto tag = format.property(kQuoteFormatId).toString();
	const auto blockTag = FindBlockTag(tag);
	if (IsTagPre(blockTag)) {
		editPreLanguage(quoteId, blockTag);
	} else {
		toggleBlockquoteCollapsed(
			quoteId,
			blockTag,
			{ block.position(), block.position() + block.length() - 1 });
	}
}

bool FieldDocument::exitQuoteWithNewBlock(int key) {
	const auto up = (key == Qt::Key_Up);
	if (!up && key != Qt::Key_Down) {
		return false;
	}
	auto cursor = _owner->textCursor();
	if (cursor.hasSelection()
		|| !cursor.blockFormat().hasProperty(kQuoteFormatId)) {
		return false;
	}
	if (up) {
		cursor.beginEditBlock();
		cursor.insertText(QString(QChar(kHardLine)), _defaultCharFormat);
		cursor.movePosition(QTextCursor::Start);
		cursor.setBlockFormat(_owner->blockFormat());
		cursor.setCharFormat(_defaultCharFormat);
		cursor.endEditBlock();
		_owner->setTextCursor(cursor);
		_owner->checkContentHeight();
	} else {
		cursor.insertBlock(_owner->blockFormat(), _defaultCharFormat);
	}
	_owner->ensureCursorVisible();
	return true;
}

bool FieldDocument::jumpOutOfBlockByBackspace() {
	auto cursor = _owner->textCursor();
	if (cursor.hasSelection()) {
		return false;
	}
	const auto position = cursor.position();
	if (!position) {
		return false;
	}
	const auto block = _document->findBlock(position);
	const auto tagId = block.blockFormat().property(kQuoteFormatId);
	if (block.position() != position || !HasBlockTag(tagId.toString())) {
		return false;
	}
	cursor.setPosition(position - 1);
	_owner->setTextCursor(cursor);
	return true;
}

} // namespace Ui

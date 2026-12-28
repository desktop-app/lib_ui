// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/fields/field_document.h"

#include "base/random.h"
#include "ui/platform/ui_platform_utility.h"
#include "ui/text/text.h"
#include "ui/widgets/fields/input_field_formats.h"
#include "ui/widgets/fields/input_field_tags.h"
#include "ui/integration.h"

#include <QtGui/QTextBlock>

#include <crl/crl_async.h>

namespace Ui {

using namespace FieldTags;

bool FieldDocument::processMarkdownReplaces(const QString &appended) {
	if (appended.isEmpty()
		|| !_markdownEnabledState.instantTagsEnabled()) {
		return false;
	}
	const auto last = appended[appended.size() - 1];
	if (last != '*'
		&& last != '_'
		&& last != '~'
		&& last != '`'
		&& last != '|') {
		return false;
	}
	const auto position = _owner->textCursor().position();
	for (const auto &tag : _lastMarkdownTags) {
		if (!tag.closed
			|| (tag.internalStart + tag.internalLength != position)
			|| (tag.internalLength <= 2 * int(tag.tag.size()))
			|| !_markdownEnabledState.enabledForTag(tag.tag)) {
			continue;
		}
		const auto edge = int(tag.tag.size());
		const auto inner = getTextWithTagsPart(
			tag.internalStart + edge,
			position - edge).text;
		const auto multiline = ranges::any_of(inner, IsNewline);
		if (inner.isEmpty()
			|| inner.front().isSpace()
			|| inner.back().isSpace()
			|| multiline) {
			continue;
		}
		const auto lineStart = _document->findBlock(
			tag.internalStart).position();
		const auto before = getTextWithTagsPart(
			lineStart,
			tag.internalStart).text;
		const auto wordStart = [&] {
			for (auto i = before.size(); i != 0; --i) {
				if (before[i - 1].isSpace()) {
					return int(i);
				}
			}
			return 0;
		}();
		if (base::StringViewMid(before, wordStart).contains(u"://")) {
			continue;
		}
		if ((tag.tag != kTagCode)
			&& (tag.tag != kTagPre)
			&& _markdownEnabledState.enabledForTag(kTagCode)
			&& (before.count(QChar('`')) % 2 == 1)) {
			continue;
		}
		// The insertText inside rebuilds _lastMarkdownTags, so pass
		// a copy of the tag, not a reference into the destroyed list.
		const auto id = tag.tag;
		return commitMarkdownReplacement(
			tag.internalStart,
			position,
			id,
			id);
	}
	return false;
}

void FieldDocument::processInstantReplaces(const QString &appended) {
	// We don't want accidentally detach InstantReplaces map.
	const auto &replaces = _instantReplaces;
	if (appended.size() != 1
		|| !_instantReplacesEnabled
		|| !replaces.maxLength) {
		return;
	}
	const auto it = replaces.reverseMap.tail.find(appended[0]);
	if (it == end(replaces.reverseMap.tail)) {
		return;
	}
	const auto position = _owner->textCursor().position();
	for (const auto &tag : _lastMarkdownTags) {
		if (tag.internalStart < position
			&& tag.internalStart + tag.internalLength >= position
			&& (tag.tag == kTagCode || IsTagPre(tag.tag))) {
			return;
		}
	}
	const auto typed = getTextWithTagsPart(
		std::max(position - replaces.maxLength, 0),
		position - 1).text;
	auto node = &it->second;
	auto i = typed.size();
	do {
		if (!node->text.isEmpty()) {
			if (appended[0] == ':' && i > 0 && typed[i - 1] == ':') {
				return; // Typing "std::thread::", not an emoji code.
			}
			applyInstantReplace(typed.mid(i) + appended, node->text);
			return;
		} else if (!i) {
			return;
		}
		const auto it = node->tail.find(typed[--i]);
		if (it == end(node->tail)) {
			return;
		}
		node = &it->second;
	} while (true);
}

void FieldDocument::processSystemTextReplaces(const QString &appended) {
	if (!_systemTextReplacesEnabled
		|| !_systemTextReplaces
		|| appended.size() != 1
		|| appended[0].isLetterOrNumber()) {
		return;
	}
	const auto position = _owner->textCursor().position();
	if (position < 2) {
		return;
	}
	for (const auto &tag : _lastMarkdownTags) {
		if (tag.internalStart < position
			&& tag.internalStart + tag.internalLength >= position
			&& (tag.tag == kTagCode || IsTagPre(tag.tag))) {
			return;
		}
	}
	const auto lookBack = std::min(position - 1, 100);
	const auto from = position - 1 - lookBack;
	auto selectCursor = _owner->textCursor();
	selectCursor.setPosition(from);
	selectCursor.setPosition(position - 1, QTextCursor::KeepAnchor);
	const auto textBefore = selectCursor.selectedText();
	if (textBefore.isEmpty()) {
		return;
	}

	auto endAnchor = _owner->textCursor();
	endAnchor.setPosition(position - 1);

	const auto id = ++_systemTextReplaces->nextId;
	_systemTextReplaces->pending.push_back({
		.id = id,
		.endAnchor = endAnchor,
		.textSent = textBefore,
	});

	const auto weak = base::make_weak(this);
	crl::async([text = textBefore, weak, id] {
		const auto result = Platform::FindSystemTextReplace(text);
		crl::on_main(weak, [=] {
			weak->applySystemTextReplace(
				id,
				result.length,
				result.replacement);
		});
	});
}

void FieldDocument::applySystemTextReplace(
		uint64 id,
		int matchLength,
		const QString &replacement) {
	if (!_systemTextReplaces) {
		return;
	}
	const auto it = ranges::find(
		_systemTextReplaces->pending,
		id,
		&SystemTextReplaces::PendingCheck::id);
	if (it == end(_systemTextReplaces->pending)) {
		return;
	}
	const auto pending = *it;
	_systemTextReplaces->pending.erase(it);

	if (matchLength <= 0) {
		return;
	}
	const auto anchorPos = pending.endAnchor.position();
	const auto from = anchorPos - matchLength;
	if (from < 0) {
		return;
	}
	const auto till = anchorPos;
	const auto original = pending.textSent.mid(
		pending.textSent.size() - matchLength);
	auto sanitized = replacement;
	if (_mode != Mode::MultiLine) {
		sanitized.replace('\n', ' ');
		sanitized.replace('\r', ' ');
	}
	commitInstantReplacement(
		from,
		till,
		sanitized,
		QString(),
		original,
		true);
}

void FieldDocument::applyInstantReplace(
		const QString &what,
		const QString &with) {
	const auto length = int(what.size());
	const auto cursor = _owner->textCursor();
	const auto position = cursor.position();
	if (cursor.hasSelection()) {
		return;
	} else if (position < length) {
		return;
	}
	commitInstantReplacement(
		position - length,
		position,
		with,
		QString(),
		what,
		true);
}

void FieldDocument::commitInstantReplacement(
		int from,
		int till,
		const QString &with,
		const QString &customEmojiData) {
	commitInstantReplacement(
		from,
		till,
		with,
		customEmojiData,
		std::nullopt,
		false);
}

void FieldDocument::commitInstantReplacement(
		int from,
		int till,
		const QString &with,
		const QString &customEmojiData,
		std::optional<QString> checkOriginal,
		bool checkIfInMonospace) {
	const auto original = getTextWithTagsPart(from, till).text;
	if (checkOriginal
		&& checkOriginal->compare(original, Qt::CaseInsensitive) != 0) {
		return;
	}

	auto cursor = _owner->textCursor();
	if (checkIfInMonospace) {
		const auto currentTag = cursor.charFormat().property(
			kTagProperty
		).toString();
		for (const auto &tag : TextUtilities::SplitTags(currentTag)) {
			if (tag == kTagCode || IsTagPre(tag)) {
				return;
			}
		}
	}
	cursor.setPosition(from);
	cursor.setPosition(till, QTextCursor::KeepAnchor);

	const auto link = customEmojiData.isEmpty()
		? QString()
		: InputField::CustomEmojiLink(customEmojiData);
	const auto unique = link.isEmpty()
		? QString()
		: MakeUniqueCustomEmojiLink(link);
	auto format = [&]() -> QTextCharFormat {
		auto emojiLength = 0;
		const auto emoji = Emoji::Find(with, &emojiLength);
		if (!emoji || with.size() != emojiLength) {
			return _defaultCharFormat;
		} else if (!customEmojiData.isEmpty()) {
			auto result = QTextCharFormat();
			result.setObjectType(kCustomEmojiFormat);
			result.setProperty(kCustomEmojiText, with);
			result.setProperty(kCustomEmojiLink, unique);
			result.setProperty(kCustomEmojiId, CustomEmojiIdFromLink(link));
			result.setVerticalAlignment(QTextCharFormat::AlignTop);
			return result;
		}
		const auto use = Integration::Instance().defaultEmojiVariant(
			emoji);
		return _owner->emojiFormat(use);
	}();
	const auto replacement = (format.isImageFormat()
		|| format.objectType() == kCustomEmojiFormat)
		? kObjectReplacement
		: with;
	format.setProperty(kInstantReplaceWhatId, original);
	format.setProperty(kInstantReplaceWithId, replacement);
	format.setProperty(
		kInstantReplaceRandomId,
		base::RandomValue<uint32>());
	ApplyTagFormat(format, cursor.charFormat());
	if (format.isImageFormat() || format.objectType() == kCustomEmojiFormat) {
		format.setVerticalAlignment(QTextCharFormat::AlignTop);
		format.setProperty(kTagProperty, TagWithoutInstantViewMath(
			format.property(kTagProperty).toString()));
	}
	if (!unique.isEmpty()) {
		format.setProperty(kTagProperty, TagWithAddedDroppingConflicts(
			format.property(kTagProperty).toString(),
			unique,
			_instantViewEditorTagsEnabled));
	}
	cursor.insertText(replacement, format);
}

bool FieldDocument::commitMarkdownReplacement(
		int from,
		int till,
		const QString &tag,
		const QString &edge) {
	const auto end = [&] {
		auto cursor = QTextCursor(_document);
		cursor.movePosition(QTextCursor::End);
		return cursor.position();
	}();

	// In case of 'pre' tag extend checked text by one symbol.
	// So that we'll know if we need to insert additional newlines.
	// "Test ```test``` Test" should become three-line text.
	const auto blocktag = (tag == kTagPre);
	const auto extendLeft = (blocktag && from > 0) ? 1 : 0;
	const auto extendRight = (blocktag && till < end) ? 1 : 0;
	const auto extended = getTextWithTagsPart(
		from - extendLeft,
		till + extendRight).text;
	const auto outer = base::StringViewMid(
		extended,
		extendLeft,
		extended.size() - extendLeft - extendRight);
	if ((outer.size() <= 2 * edge.size())
		|| (!edge.isEmpty()
			&& !(outer.startsWith(edge) && outer.endsWith(edge)))) {
		return false;
	}

	// In case of 'pre' tag check if we need to remove one of two newlines.
	// "Test\n```\ntest\n```" should become two-line text + newline.
	const auto innerRight = edge.size();
	const auto checkIfTwoNewlines = blocktag
		&& (extendLeft > 0)
		&& IsNewline(extended[0]);
	const auto innerLeft = [&] {
		const auto simple = edge.size();
		if (!checkIfTwoNewlines) {
			return simple;
		}
		const auto last = outer.size() - innerRight;
		for (auto check = simple; check != last; ++check) {
			const auto ch = outer.at(check);
			if (IsNewline(ch)) {
				return check + 1;
			} else if (!Text::IsSpace(ch)) {
				break;
			}
		}
		return simple;
	}();
	const auto innerLength = outer.size() - innerLeft - innerRight;

	// Prepare the final "insert" replacement for the "outer" text part.
	const auto newlineleft = blocktag
		&& (extendLeft > 0)
		&& !IsNewline(extended[0])
		&& !IsNewline(outer.at(innerLeft));
	const auto newlineright = blocktag
		&& (!extendRight || !IsNewline(extended[extended.size() - 1]))
		&& !IsNewline(outer.at(outer.size() - innerRight - 1));
	const auto insert = (newlineleft ? "\n" : "")
		+ outer.mid(innerLeft, innerLength).toString()
		+ (newlineright ? "\n" : "");

	// Trim inserted tag, so that all newlines are left outside.
	_insertedTags.clear();
	auto tagFrom = newlineleft ? 1 : 0;
	auto tagTill = insert.size() - (newlineright ? 1 : 0);
	for (; tagFrom != tagTill; ++tagFrom) {
		const auto ch = insert.at(tagFrom);
		if (!IsNewline(ch)) {
			break;
		}
	}
	for (; tagTill != tagFrom; --tagTill) {
		const auto ch = insert.at(tagTill - 1);
		if (!IsNewline(ch)) {
			break;
		}
	}
	if (tagTill > tagFrom) {
		_insertedTags.push_back({
			tagFrom,
			int(tagTill - tagFrom),
			tag,
		});
	}

	// Replace.
	auto cursor = _owner->textCursor();
	cursor.setPosition(from);
	cursor.setPosition(till, QTextCursor::KeepAnchor);
	auto format = _defaultCharFormat;
	if (!edge.isEmpty()) {
		format.setProperty(kReplaceTagId, edge);
		_reverseMarkdownReplacement = true;
	}
	_insertedTagsAreFromMime = false;
	_committingMarkdownReplacement = true;
	const auto guard = gsl::finally([&] {
		_committingMarkdownReplacement = false;
	});
	cursor.insertText(insert, format);
	_insertedTags.clear();

	cursor.setCharFormat(_defaultCharFormat);
	_owner->setTextCursor(cursor);

	// Fire the tag to the spellchecker.
	_owner->markdownReplaced({ from, till, -1, -1, false, tag });

	return true;
}

bool FieldDocument::revertFormatReplace() {
	const auto cursor = _owner->textCursor();
	const auto position = cursor.position();
	if (position <= 0 || cursor.hasSelection()) {
		return false;
	}
	const auto inside = position - 1;
	const auto document = _document;
	const auto block = document->findBlock(inside);
	if (block == document->end()) {
		return false;
	}
	for (auto i = block.begin(); !i.atEnd(); ++i) {
		const auto fragment = i.fragment();
		const auto fragmentStart = fragment.position();
		const auto fragmentEnd = fragmentStart + fragment.length();
		if (fragmentEnd <= inside) {
			continue;
		} else if (fragmentStart > inside || fragmentEnd != position) {
			return false;
		}
		const auto current = fragment.charFormat();
		if (current.hasProperty(kInstantReplaceWithId)) {
			const auto with = current.property(kInstantReplaceWithId);
			const auto string = with.toString();
			if (fragment.text() != string) {
				return false;
			}
			auto replaceCursor = cursor;
			replaceCursor.setPosition(fragmentStart);
			replaceCursor.setPosition(fragmentEnd, QTextCursor::KeepAnchor);
			const auto what = current.property(kInstantReplaceWhatId);
			auto format = _defaultCharFormat;
			format.merge(_owner->tagFormat(TagWithoutCustomEmoji( current.property(kTagProperty).toString())));
			format.setProperty(kReplaceTagId, current.property(kReplaceTagId));
			replaceCursor.insertText(what.toString(), format);
			return true;
		} else if (_reverseMarkdownReplacement
			&& current.hasProperty(kReplaceTagId)) {
			const auto tag = current.property(kReplaceTagId).toString();
			if (tag.isEmpty()) {
				return false;
			} else if (auto test = i; !(++test).atEnd()) {
				const auto format = test.fragment().charFormat();
				if (format.property(kReplaceTagId).toString() == tag) {
					return false;
				}
			} else if (auto test = block; test.next() != document->end()) {
				const auto begin = test.begin();
				if (begin != test.end()) {
					const auto format = begin.fragment().charFormat();
					if (format.property(kReplaceTagId).toString() == tag) {
						return false;
					}
				}
			}

			const auto first = [&] {
				auto checkBlock = block;
				auto checkLast = i;
				while (true) {
					for (auto j = checkLast; j != checkBlock.begin();) {
						--j;
						const auto format = j.fragment().charFormat();
						if (format.property(kReplaceTagId) != tag) {
							return ++j;
						}
					}
					if (checkBlock == document->begin()) {
						return checkBlock.begin();
					}
					checkBlock = checkBlock.previous();
					checkLast = checkBlock.end();
				}
			}();
			const auto from = first.fragment().position();
			const auto till = fragmentEnd;
			auto replaceCursor = cursor;
			replaceCursor.setPosition(from);
			replaceCursor.setPosition(till, QTextCursor::KeepAnchor);
			replaceCursor.insertText(
				tag + getTextWithTagsPart(from, till).text + tag,
				_defaultCharFormat);
			return true;
		}
		return false;
	}
	return false;
}

} // namespace Ui

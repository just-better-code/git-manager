// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "ConflictComparison.h"
#include <algorithm>

namespace {
using Block = git::IndexEditorState::Block;

QByteArray normalized(QByteArray bytes) {
  return bytes.replace("\r\n", "\n").replace('\r', '\n');
}

// Retain byte offsets for each real line and the terminal boundary. A final
// newline is part of the preceding line, not a synthetic empty diff line.
struct Lines {
  QByteArray bytes;
  QVector<int> offsets{0};
  explicit Lines(const QByteArray &input) : bytes(input) {
    for (int i = 0; i < bytes.size(); ++i) {
      if (bytes[i] == '\r' && i + 1 < bytes.size() && bytes[i + 1] == '\n') ++i;
      if (bytes[i] == '\n' || bytes[i] == '\r') offsets << i + 1;
    }
    if (offsets.last() != bytes.size()) offsets << int(bytes.size());
  }
  int count() const { return int(offsets.size()) - 1; }
  int lineAt(int byte) const {
    return int(std::upper_bound(offsets.cbegin(), offsets.cend(), byte) -
               offsets.cbegin()) - 1;
  }
  QByteArray slice(int start, int count) const {
    return bytes.mid(offsets[start], offsets[start + count] - offsets[start]);
  }
};

template<typename Ranges, typename Coordinates>
int mapRanges(const Ranges &ranges, bool fromResult, int line, Coordinates coords) {
  // Both axes are monotonic, including zero-width changes at the same
  // boundary. Select the last range starting at or before the anchor.
  const auto after = std::upper_bound(ranges.cbegin(), ranges.cend(), line,
      [&](int row, const auto &range) {
        const auto span = coords(range);
        return row < (fromResult ? span.resultStart : span.sourceStart);
      });
  if (after == ranges.cbegin()) return qMax(0, line);
  const auto span = coords(*(after - 1));
  const int from = fromResult ? span.resultStart : span.sourceStart;
  const int count = fromResult ? span.resultCount : span.sourceCount;
  const int to = fromResult ? span.sourceStart : span.resultStart;
  const int toCount = fromResult ? span.sourceCount : span.resultCount;
  if (count && line < from + count)
    return to + qMin(line - from, toCount);
  return qMax(0, line + to + toCount - from - count);
}

conflict::Span ordinary(const Block &block) {
  return {block.indexStart, block.indexCount, block.sourceStart, block.sourceCount,
          block.indexCount == 0 ? DiffConnections::Addition :
          block.sourceCount == 0 ? DiffConnections::Deletion : DiffConnections::Replacement, -1};
}

struct Match { int start = -1, count = 0; };

// Exact whole-line payload matches nearest to the canonical diff's mapped
// position, not the first identical string in the source file. Searching
// bytes forwards/backwards avoids rescanning every line for a long payload.
Match matchChoice(const Lines &source, const Lines &choice, int anchor, int minimum, int maximum) {
  if (!choice.count()) return {qBound(minimum, anchor, maximum), 0};
  if (minimum >= maximum) return {};
  const auto sourceSize = int(source.bytes.size());
  const auto needleSize = int(choice.bytes.size());
  const int firstByte = source.offsets[minimum];
  const int lastByte = source.offsets[maximum];
  const auto haystack = QByteArray::fromRawData(source.bytes.constData() + firstByte, lastByte - firstByte);
  const bool bom = minimum == 0 && source.bytes.startsWith("\xef\xbb\xbf");
  auto valid = [&](int byte, int size) -> Match {
    const int start = source.lineAt(byte);
    if (start < minimum || start >= maximum ||
        (source.offsets[start] != byte && !(bom && byte == 3))) return {};
    const int end = source.lineAt(byte + size);
    if (end > maximum || source.offsets[end] != byte + size || end - start != choice.count()) return {};
    return {start, end - start};
  };
  Match best;
  auto keep = [&](Match candidate) {
    if (candidate.start >= 0 &&
        (best.start < 0 || qAbs(candidate.start - anchor) < qAbs(best.start - anchor) ||
         (qAbs(candidate.start - anchor) == qAbs(best.start - anchor) && candidate.start < best.start)))
      best = candidate;
  };
  const int anchorByte = source.offsets[qBound(minimum, anchor, maximum)] - firstByte;
  for (int byte = haystack.indexOf(choice.bytes, anchorByte);
       byte >= 0; byte = haystack.indexOf(choice.bytes, byte + 1)) {
    auto candidate = valid(firstByte + byte, needleSize);
    if (candidate.start >= 0) { keep(candidate); break; }
  }
  const int backwardStart = qMin(lastByte - firstByte - needleSize, anchorByte);
  if (backwardStart >= 0) {
    for (int byte = haystack.lastIndexOf(choice.bytes, backwardStart); byte >= 0;) {
      auto candidate = valid(firstByte + byte, needleSize);
      if (candidate.start >= 0) { keep(candidate); break; }
      if (byte == 0) break;
      byte = haystack.lastIndexOf(choice.bytes, byte - 1);
    }
  }
  // Git may need an extra separator newline before a marker when its source
  // ends without an EOL. Match that exact suffix only at the true source EOF.
  if (maximum == source.count() && choice.bytes.endsWith('\n') &&
      !source.bytes.endsWith('\n') && needleSize > 1) {
    const int size = needleSize - 1;
    const int byte = sourceSize - size;
    if (byte >= firstByte && source.bytes.endsWith(choice.bytes.left(size)))
      keep(valid(byte, size));
  }
  return best;
}
}

conflict::Comparison conflict::compare(const QByteArray &sourceBytes, const QByteArray &resultBytes,
                                      const QVector<git::ConflictBlock> &conflicts, int side) {
  const Lines source(normalized(sourceBytes)), result(normalized(resultBytes)), rawResult(resultBytes);
  Comparison output;
  const auto raw = git::IndexEditorState::blocks(source.bytes, result.bytes);
  const auto rawMap = [&](int line) { return qBound(0, mapRanges(raw, true, line, ordinary), source.count()); };
  struct ConflictRange { int index, resultStart, resultCount, choiceStart; bool hasChoice; Lines choice; };
  QVector<ConflictRange> ranges;
  ranges.reserve(conflicts.size());
  for (int i = 0; i < conflicts.size(); ++i) {
    const auto &block = conflicts[i];
    if (block.start < 0 || block.length <= 0 ||
        qint64(block.start) + block.length > resultBytes.size()) continue;
    const int first = rawResult.lineAt(block.start);
    const int last = rawResult.lineAt(block.start + block.length - 1);
    const Lines ours(normalized(block.ours)), base(normalized(block.base));
    const auto &choice = side == 0 ? block.ours : side == 1 ? block.theirs : block.base;
    int choiceStart = first + 1;
    if (side == 1) choiceStart += 1 + ours.count() + (block.hasBase ? 1 + base.count() : 0);
    else if (side == 2) choiceStart += 1 + ours.count();
    ranges << ConflictRange{i, first, last - first + 1, choiceStart,
                            side != 2 || block.hasBase, Lines(normalized(choice))};
  }
  std::stable_sort(ranges.begin(), ranges.end(), [](const auto &a, const auto &b) {
    return a.resultStart < b.resultStart;
  });
  if (ranges.isEmpty()) {
    output.blocks = raw;
    for (const auto &block : raw) output.spans << ordinary(block);
    return output;
  }

  // Conflict spans are anchors. Diff the ordinary gaps separately so a hunk
  // spanning an adjacent unrelated edit and a Git marker can never cause
  // that unrelated edit to disappear or an ordinary Take to consume markers.
  int sourceCursor = 0, resultCursor = 0;
  const auto gap = [&](int sourceEnd, int resultEnd) {
    const auto changes = git::IndexEditorState::blocks(
        source.slice(sourceCursor, sourceEnd - sourceCursor),
        result.slice(resultCursor, resultEnd - resultCursor));
    for (auto block : changes) {
      block.indexStart += sourceCursor;
      block.sourceStart += resultCursor;
      output.blocks << block;
      output.spans << ordinary(block);
    }
  };
  for (int i = 0; i < ranges.size(); ++i) {
    const auto &range = ranges[i];
    if (range.resultStart < resultCursor) continue;
    const int resultEnd = range.resultStart + range.resultCount;
    // Limit the search to the monotonic source range before the next marker.
    // The side's exact text is often several marker lines into Result (Theirs
    // and Base), so anchor on that payload rather than its opening marker.
    const int anchor = qMax(sourceCursor, rawMap(range.choiceStart));
    const int maximum = i + 1 < ranges.size()
        ? qMax(qMin(source.count(), anchor + range.choice.count()),
               rawMap(ranges[i + 1].resultStart))
        : source.count();
    Match match;
    if (range.hasChoice) {
      match = matchChoice(source, range.choice, anchor, sourceCursor, maximum);
    }
    if (match.start < 0) {
      // Missing diff3 base section or a manually edited marker body: retain
      // a conservative mapped range, not arbitrary same-looking source bytes.
      const int start = qMax(sourceCursor, rawMap(range.resultStart));
      const int end = qBound(start, rawMap(resultEnd), source.count());
      match = {start, end - start};
    }
    gap(match.start, range.resultStart);
    output.spans << Span{match.start, match.count, range.resultStart, range.resultCount,
                         DiffConnections::Conflict, range.index};
    sourceCursor = match.start + match.count;
    resultCursor = resultEnd;
  }
  gap(source.count(), result.count());
  return output;
}

int conflict::mapLine(const Comparison &comparison, bool fromResult, int line) {
  return mapRanges(comparison.spans, fromResult, qMax(0, line),
                   [](const Span &span) { return span; });
}

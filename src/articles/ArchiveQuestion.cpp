#include "ArchiveQuestion.h"

#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include "Articles.h"
#include "ClippingStore.h"
#include "activities/RenderLock.h"
#include "activities/home/BookActions.h"
#include "activities/util/ConfirmationActivity.h"

namespace articles {
namespace {

// Enough to recognise the article; the whole of a long title fills the dialog.
std::string shortTitle(std::string title) {
  constexpr size_t MAX_CHARS = 60;
  size_t chars = 0;
  for (size_t i = 0; i < title.size(); ++i) {
    if ((static_cast<unsigned char>(title[i]) & 0xC0) == 0x80) continue;  // inside a character
    if (++chars > MAX_CHARS) {
      title.resize(i);
      while (!title.empty() && title.back() == ' ') title.pop_back();
      return title + "...";
    }
  }
  return title;
}

}  // namespace

std::unique_ptr<ConfirmationActivity> makeArchiveQuestion(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                          const std::string& path,
                                                          const bool ignoreInitialConfirmRelease, bool& canArchive) {
  canArchive = hasBookmark(path);
  std::string heading, body;
  if (!canArchive) {
    body = tr(STR_ARTICLE_NOT_FROM_READECK);
  } else {
    heading = tr(STR_ARTICLE_ARCHIVE);
    heading += " \"" + shortTitle(titleOf(path)) + "\"?";
    body = tr(STR_ARTICLE_ARCHIVE_EXPLANATION);
    if (ClippingStore::hasStoredStateForFilePath(path, "epub")) {
      body += ' ';
      body += tr(STR_ARTICLE_ARCHIVE_CLIPPINGS);
    }
  }
  auto question =
      makeUniqueNoThrow<ConfirmationActivity>(renderer, mappedInput, heading, body, ignoreInitialConfirmRelease, true);
  if (!question) {
    LOG_ERR("ART", "OOM: archive question");
  } else if (canArchive) {
    question->setOptionLabels(StrId::STR_CANCEL, StrId::STR_ARTICLE_ARCHIVE);
    question->startOnConfirm();  // undone in Readeck, or by downloading it again
  } else {
    question->setSingleOption();
  }
  return question;
}

bool archiveAndTell(GfxRenderer& renderer, const std::string& path) {
  const ArchiveResult result = archive(path);
  const bool queued = result == ArchiveResult::Queued;
  {
    RenderLock lock;
    BookActions::drawToast(renderer, queued                               ? tr(STR_ARTICLE_ARCHIVED)
                                     : result == ArchiveResult::QueueFull ? tr(STR_ARTICLE_QUEUE_FULL)
                                                                          : tr(STR_ERROR_GENERAL_FAILURE));
  }
  delay(queued ? 700 : 1500);
  return queued;
}

}  // namespace articles

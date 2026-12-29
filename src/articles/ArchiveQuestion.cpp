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

std::unique_ptr<ConfirmationActivity> makeArchiveQuestion(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                          const std::string& path,
                                                          const bool ignoreInitialConfirmRelease, bool& canArchive) {
  canArchive = hasBookmark(path);
  std::string body;
  if (!canArchive) {
    body = tr(STR_ARTICLE_NOT_FROM_READECK);
  } else {
    body = '"' + titleOf(path) + "\". ";
    body += tr(STR_ARTICLE_ARCHIVE_EXPLANATION);
    if (ClippingStore::hasStoredStateForFilePath(path, "epub")) {
      body += ' ';
      body += tr(STR_ARTICLE_ARCHIVE_CLIPPINGS);
    }
  }
  auto question = makeUniqueNoThrow<ConfirmationActivity>(renderer, mappedInput,
                                                          canArchive ? tr(STR_ARTICLE_ARCHIVE_QUESTION) : std::string{},
                                                          body, ignoreInitialConfirmRelease, true);
  if (!question) {
    LOG_ERR("ART", "OOM: archive question");
  } else if (canArchive) {
    question->setOptionLabels(StrId::STR_CANCEL, StrId::STR_ARTICLE_ARCHIVE);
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

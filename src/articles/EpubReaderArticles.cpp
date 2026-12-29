// Storyteller-fork addition to EpubReaderActivity: archiving a saved article
// from the reader menu or from the end of the article.

#include <Epub.h>
#include <Logging.h>

#include "ArchiveQuestion.h"
#include "activities/ActivityManager.h"
#include "activities/reader/EpubReaderActivity.h"
#include "activities/util/ConfirmationActivity.h"

void EpubReaderActivity::askToArchiveArticle(const bool returnToReaderMenu) {
  if (!epub) return;
  pauseReadingPaceTimer("archive_article");
  const std::string path = epub->getPath();
  bool canArchive = false;
  auto question = articles::makeArchiveQuestion(renderer, mappedInput, path, false, canArchive);
  if (!question) {
    resumeReadingPaceTimer("archive_article_alloc_failed");
    requestUpdate();
    return;
  }
  startActivityForResult(std::move(question),
                         [this, path, canArchive, returnToReaderMenu](const ActivityResult& result) {
                           if (!result.isCancelled && canArchive && articles::archiveAndTell(renderer, path)) {
                             // The file stays until Readeck confirms, so closing saves as usual.
                             activityManager.goToArticles();
                             return;
                           }
                           resumeReadingPaceTimer("archive_article_return");
                           if (returnToReaderMenu)
                             openReaderMenu();
                           else
                             requestUpdate();
                         });
}

#pragma once

#include <memory>
#include <string>

class ConfirmationActivity;
class GfxRenderer;
class MappedInputManager;

namespace articles {

// "Archive this article?", or a notice when it cannot be archived. Asked the
// same way from the list, the reader menu and the end of an article. Warns when
// the article has clippings, because the plugin sends highlights only for
// articles that are still on the card. Null when out of memory.
// `canArchive` tells the caller whether a confirmed answer means "archive".
std::unique_ptr<ConfirmationActivity> makeArchiveQuestion(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                          const std::string& path, bool ignoreInitialConfirmRelease,
                                                          bool& canArchive);

// Queues the archive after a confirmed question and says so on the panel, or
// why it could not. True when the article left the list.
bool archiveAndTell(GfxRenderer& renderer, const std::string& path);

}  // namespace articles

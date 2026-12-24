// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include <ngen/rhi/device.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ngen::rhi::vulkan::test_support
{
    struct LoggedMessage
    {
        Severity severity;
        std::string text;
    };

    // Collects what a device sends to its message sink. The sink shares the log, so it may outlive this object.
    class MessageLog
    {
    public:
        [[nodiscard]] MessageSink sink() const
        {
            return [messages = messages_](const Severity severity, const std::string_view text) {
                messages->push_back(LoggedMessage{severity, std::string(text)});
            };
        }

        [[nodiscard]] const std::vector<LoggedMessage> &messages() const
        {
            return *messages_;
        }

        // The Warning and Error messages, one per line, for a failure message; empty when there are none.
        [[nodiscard]] std::string problems() const
        {
            std::string text;
            for (const LoggedMessage &message : *messages_)
            {
                if (message.severity != Severity::Info)
                {
                    text += (message.severity == Severity::Error ? "[error] " : "[warning] ") + message.text + "\n";
                }
            }
            return text;
        }

        void clear() const
        {
            messages_->clear();
        }

    private:
        std::shared_ptr<std::vector<LoggedMessage>> messages_ = std::make_shared<std::vector<LoggedMessage>>();
    };
} // namespace ngen::rhi::vulkan::test_support

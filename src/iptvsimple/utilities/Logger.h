/*
 *  Copyright (C) 2005-2021 Team Kodi (https://kodi.tv)
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSE.md for more information.
 */

#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <string>

namespace iptvsimple
{
  namespace utilities
  {
    /**
     * Represents the log level
     */
    enum LogLevel
    {
      LEVEL_DEBUG,
      LEVEL_INFO,
      LEVEL_WARNING,
      LEVEL_ERROR,
      LEVEL_FATAL
    };

    /**
     * Short-hand for a function that acts as the logger implementation
     */
    typedef std::function<void(LogLevel level, const char* message)> LoggerImplementation;

    /**
     * The logger class. It is a singleton that by default comes with no
     * underlying implementation. It is up to the user to supply a suitable
     * implementation as a lambda using SetImplementation().
     */
    class Logger
    {
    public:
      /**
       * Returns the singleton instance
       * @return
       */
      static Logger& GetInstance();

      /**
       * Logs the specified message using the specified log level
       * @param level the log level
       * @param message the log message
       * @param ... parameters for the log message
       */
      static void Log(LogLevel level, const char* message, ...);

      /**
       * Configures the logger to use the specified implementation
       * @param implementation lambda
       */
      void SetImplementation(LoggerImplementation implementation);

      /**
       * Sets the prefix to use in log messages
       * @param prefix
       */
      void SetPrefix(const std::string& prefix);

      /**
       * Sets the minimum level a message must have to be formatted and forwarded at
       * all. Levels below it return before any formatting, so a debug-disabled run
       * does not pay for the many per-line debug messages the load paths emit.
       * @param level the minimum level to log
       */
      static void SetLogLevel(LogLevel level);

      /**
       * Replaces the specified text in every later log message
       * @param text the text to hide, e.g. login details in a URL
       * @param replacement what is logged instead
       */
      void AddRedaction(const std::string& text, const std::string& replacement);

    private:
      Logger();

      /**
       * The logger implementation
       */
      LoggerImplementation m_implementation;

      /**
       * The log message prefix
       */
      std::string m_prefix;

      /**
       * The minimum level a message must have to be logged. The default keeps debug
       * messages, so nothing changes until the instance settings lower it. The settings
       * path writes it while the load and EPG threads read it, so it is atomic.
       */
      std::atomic<LogLevel> m_logLevel{LEVEL_DEBUG};

      // Longest first, so a password that begins with an older one is still hidden whole
      struct LongestFirst
      {
        bool operator()(const std::string& a, const std::string& b) const
        {
          return a.size() != b.size() ? a.size() > b.size() : a < b;
        }
      };

      std::mutex m_redactionsMutex;
      std::map<std::string, std::string, LongestFirst> m_redactions;
    };
  } // namespace utilities
} // namespace iptvsimple

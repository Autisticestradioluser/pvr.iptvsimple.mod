/*
 *  Copyright (C) 2005-2020 Team Kodi
 *  https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSE.md for more information.
 */

#include "MediaEntry.h"

#include "../InstanceSettings.h"

#include <kodi/General.h>
#include <kodi/tools/StringUtils.h>

#include <sstream>

using namespace iptvsimple;
using namespace iptvsimple::data;
using namespace kodi::tools;

void MediaEntry::Reset()
{
  // From BaseEntry
  m_genreType = 0;
  m_genreSubType = 0;
  m_year = 0;
  m_episodeNumber = EPG_TAG_INVALID_SERIES_EPISODE;
  m_episodePartNumber = EPG_TAG_INVALID_SERIES_EPISODE;
  m_seasonNumber = EPG_TAG_INVALID_SERIES_EPISODE;
  m_firstAired.clear();
  m_title.clear();
  m_episodeName.clear();
  m_plotOutline.clear();
  m_plot.clear();
  m_iconPath.clear();
  m_genreString.clear();
  m_cast.clear();
  m_director.clear();
  m_writer.clear();
  m_parentalRating.clear();
  m_parentalRatingSystem.clear();
  m_parentalRatingIconPath.clear();
  m_starRating = 0;
  m_new = false;
  m_premiere = false;

  // From MediaEntry
  m_mediaEntryId.clear();
  m_radio = false;
  m_duration = 0;
  m_playCount = 0;
  m_lastPlayedPosition = 0;
  m_nextSyncTime = 0;
  m_streamURL.clear();
  m_providerName.clear();
  m_providerUniqueId = PVR_PROVIDER_INVALID_UID;
  m_directory.clear();
  m_sizeInBytes = 0;

  m_tvgShift = 0;
}

std::string MediaEntry::ExtractFolderTitle(const std::string& title)
{
  // One compiled pattern shared by every call; this runs for each media entry, twice.
  static const std::regex pattern(" *[sS]\\.?[0-9]+ ?[eE][pP]?\\.?[0-9]+/?[0-9]*");
  std::stringstream result;
  std::regex_replace(std::ostream_iterator<char>(result), title.begin(), title.end(), pattern, "");
  std::string folderTitle = result.str();
  StringUtils::Trim(folderTitle);

  if (title != folderTitle)
    return folderTitle;

  return title;
}

void MediaEntry::UpdateFrom(const iptvsimple::data::Channel& channel)
{
  m_radio = channel.IsRadio();
  // we store channel name here in case there is no epg entry
  m_m3uName = channel.GetChannelName();
  m_title = m_m3uName;
  m_iconPath = channel.GetIconPath();
  m_tvgId = channel.GetTvgId();
  m_tvgName = channel.GetTvgId();
  m_tvgShift = channel.GetTvgShift();
  m_startTime = std::time(nullptr);

  m_providerUniqueId = channel.GetProviderUniqueId();
  m_properties = channel.GetProperties();
  m_inputStreamName = channel.GetInputStreamName();

  m_folderTitle = ExtractFolderTitle(m_title);
}

std::string MediaEntry::GetSeasonPrefix(int seasonNumber)
{
  if (seasonNumber != EPG_TAG_INVALID_SERIES_EPISODE)
  {
    if (seasonNumber < 10)
      return "S0" + std::to_string(seasonNumber);
    else
      return "S" + std::to_string(seasonNumber);
  }

  return {};
}

namespace
{

std::string GetEpisodePrefix(int episodeNumber)
{
  if (episodeNumber != EPG_TAG_INVALID_SERIES_EPISODE)
  {
    if (episodeNumber < 10)
      return "E0" + std::to_string(episodeNumber);
    else
      return "E" + std::to_string(episodeNumber);
  }

  return {};
}

} // unnamed namespace

bool MediaEntry::LastPathSegmentEquals(std::string_view directory, std::string_view title)
{
  while (!directory.empty() && directory.back() == '/')
    directory.remove_suffix(1);

  const size_t slash = directory.rfind('/');
  const std::string_view segment =
      (slash == std::string_view::npos) ? directory : directory.substr(slash + 1);

  if (segment.empty() || segment.size() != title.size())
    return false;

  for (size_t i = 0; i < segment.size(); ++i)
  {
    char a = segment[i];
    char b = title[i];
    if (a >= 'A' && a <= 'Z')
      a = static_cast<char>(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z')
      b = static_cast<char>(b - 'A' + 'a');
    if (a != b)
      return false;
  }

  return true;
}

std::string MediaEntry::CreateTitle(std::string_view title, int seasonNumber, int episodeNumber, std::shared_ptr<InstanceSettings> settings)
{
  if (settings->IncludeShowInfoInMediaTitle() &&
      (seasonNumber != EPG_TAG_INVALID_SERIES_EPISODE ||
       episodeNumber != EPG_TAG_INVALID_SERIES_EPISODE))
  {
    std::string newTitle;
    if (seasonNumber != EPG_TAG_INVALID_SERIES_EPISODE)
      newTitle = GetSeasonPrefix(seasonNumber);
    if (episodeNumber != EPG_TAG_INVALID_SERIES_EPISODE)
      newTitle += GetEpisodePrefix(episodeNumber);

    if (!newTitle.empty())
    {
      newTitle.append(" - ");
      newTitle.append(title.data(), title.size());
      return newTitle;
    }
  }

  return std::string(title);
}

std::string MediaEntry::FixPath(std::string_view path)
{
  if (path.empty())
    return "/";

  const bool addFront = path.front() != '/';
  const bool addBack = path.back() != '/';
  std::string newPath;
  newPath.reserve(path.size() + (addFront ? 1 : 0) + (addBack ? 1 : 0));
  if (addFront)
    newPath.push_back('/');
  newPath.append(path.data(), path.size());
  if (addBack)
    newPath.push_back('/');
  return newPath;
}

void MediaEntry::SetDirectory(const std::string& value)
{
  m_directory = FixPath(value);
}

std::string MediaEntry::GetProperty(const std::string& propName) const
{
  auto propPair = m_properties.find(propName);
  if (propPair != m_properties.end())
    return propPair->second;

  return {};
}

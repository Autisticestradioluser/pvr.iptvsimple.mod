/*
 *  Copyright (C) 2005-2020 Team Kodi
 *  https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSE.md for more information.
 */

#include "Media.h"

#include "utilities/Logger.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <regex>
#include <unordered_set>

#include <kodi/General.h>
#include <kodi/tools/StringUtils.h>

using namespace iptvsimple;
using namespace iptvsimple::data;
using namespace iptvsimple::utilities;
using namespace kodi::tools;

namespace
{
constexpr uint32_t NOT_FOUND = std::numeric_limits<uint32_t>::max();

uint64_t HashBytes(std::string_view text)
{
  uint64_t hash = 1469598103934665603ULL;
  for (const char c : text)
  {
    hash ^= static_cast<unsigned char>(c);
    hash *= 1099511628211ULL;
  }
  return hash;
}

// Matches kodi::tools::StringUtils::ToLower, which lowercases ASCII characters.
uint64_t HashLowered(std::string_view text)
{
  uint64_t hash = 1469598103934665603ULL;
  for (const char c : text)
  {
    unsigned char uc = static_cast<unsigned char>(c);
    if (uc >= 'A' && uc <= 'Z')
      uc = static_cast<unsigned char>(uc + ('a' - 'A'));
    hash ^= uc;
    hash *= 1099511628211ULL;
  }
  return hash;
}

uint64_t MixKey(uint64_t key)
{
  key += 0x9E3779B97F4A7C15ULL;
  key = (key ^ (key >> 30)) * 0xBF58476D1CE4E5B9ULL;
  key = (key ^ (key >> 27)) * 0x94D049BB133111EBULL;
  return key ^ (key >> 31);
}

struct StringHash
{
  using is_transparent = void;

  size_t operator()(std::string_view text) const { return static_cast<size_t>(HashBytes(text)); }
};

struct StringEqual
{
  using is_transparent = void;

  bool operator()(std::string_view lhs, std::string_view rhs) const { return lhs == rhs; }
};

// Append-only string storage with stable addresses; strings are NUL-terminated so their
// string_view data can be passed as C strings.
class StringArena
{
public:
  std::string_view Add(std::string_view text)
  {
    if (text.empty())
      return {};

    const size_t needed = text.size() + 1;
    if (needed > m_remaining)
      Allocate(needed);

    char* dst = m_current;
    std::memcpy(dst, text.data(), text.size());
    dst[text.size()] = '\0';
    m_current += needed;
    m_remaining -= needed;
    return {dst, text.size()};
  }

  std::string_view Intern(std::string_view text)
  {
    if (text.empty())
      return {};

    const auto it = m_interned.find(text);
    if (it != m_interned.end())
      return *it;

    const std::string_view added = Add(text);
    m_interned.insert(added);
    return added;
  }

private:
  void Allocate(size_t needed)
  {
    const size_t size = std::max<size_t>(needed, 65536);
    m_blocks.emplace_back(std::make_unique<char[]>(size));
    m_current = m_blocks.back().get();
    m_remaining = size;
  }

  std::vector<std::unique_ptr<char[]>> m_blocks;
  char* m_current{nullptr};
  size_t m_remaining{0};
  std::unordered_set<std::string_view, StringHash, StringEqual> m_interned;
};

// Open addressing hash map from 64 bit key to 32 bit value; the stored value is offset by
// one so that zero marks an empty slot. The first value inserted for a key wins.
class FlatIndex
{
public:
  void Clear()
  {
    m_slots.clear();
    m_size = 0;
  }

  void Insert(uint64_t key, uint32_t value)
  {
    if ((m_size + 1) * 10 >= m_slots.size() * 7)
      Rehash(m_slots.empty() ? 16 : m_slots.size() * 2);

    Slot& slot = FindSlot(key);
    if (slot.value == 0)
    {
      slot.key = key;
      slot.value = value + 1;
      ++m_size;
    }
  }

  uint32_t Find(uint64_t key) const
  {
    if (m_slots.empty())
      return NOT_FOUND;

    const size_t mask = m_slots.size() - 1;
    size_t position = static_cast<size_t>(MixKey(key)) & mask;
    while (m_slots[position].value != 0)
    {
      if (m_slots[position].key == key)
        return m_slots[position].value - 1;
      position = (position + 1) & mask;
    }
    return NOT_FOUND;
  }

private:
  struct Slot
  {
    uint64_t key{0};
    uint32_t value{0};
  };

  Slot& FindSlot(uint64_t key)
  {
    const size_t mask = m_slots.size() - 1;
    size_t position = static_cast<size_t>(MixKey(key)) & mask;
    while (m_slots[position].value != 0 && m_slots[position].key != key)
      position = (position + 1) & mask;
    return m_slots[position];
  }

  void Rehash(size_t capacity)
  {
    std::vector<Slot> old = std::move(m_slots);
    m_slots.assign(capacity, Slot{});
    m_size = 0;
    for (const Slot& slot : old)
    {
      if (slot.value != 0)
      {
        Slot& target = FindSlot(slot.key);
        target.key = slot.key;
        target.value = slot.value;
        ++m_size;
      }
    }
  }

  std::vector<Slot> m_slots;
  size_t m_size{0};
};

// Open addressing counter keyed by 64 bit hash.
class FlatCounter
{
public:
  void Clear()
  {
    m_slots.clear();
    m_size = 0;
  }

  void Increment(uint64_t key)
  {
    if ((m_size + 1) * 10 >= m_slots.size() * 7)
      Rehash(m_slots.empty() ? 16 : m_slots.size() * 2);

    Slot& slot = FindSlot(key);
    if (slot.count == 0)
    {
      slot.key = key;
      ++m_size;
    }
    ++slot.count;
  }

  uint32_t Get(uint64_t key) const
  {
    if (m_slots.empty())
      return 0;

    const size_t mask = m_slots.size() - 1;
    size_t position = static_cast<size_t>(MixKey(key)) & mask;
    while (m_slots[position].count != 0)
    {
      if (m_slots[position].key == key)
        return m_slots[position].count;
      position = (position + 1) & mask;
    }
    return 0;
  }

private:
  struct Slot
  {
    uint64_t key{0};
    uint32_t count{0};
  };

  Slot& FindSlot(uint64_t key)
  {
    const size_t mask = m_slots.size() - 1;
    size_t position = static_cast<size_t>(MixKey(key)) & mask;
    while (m_slots[position].count != 0 && m_slots[position].key != key)
      position = (position + 1) & mask;
    return m_slots[position];
  }

  void Rehash(size_t capacity)
  {
    std::vector<Slot> old = std::move(m_slots);
    m_slots.assign(capacity, Slot{});
    m_size = 0;
    for (const Slot& slot : old)
    {
      if (slot.count != 0)
      {
        Slot& target = FindSlot(slot.key);
        target.key = slot.key;
        target.count = slot.count;
        ++m_size;
      }
    }
  }

  std::vector<Slot> m_slots;
  size_t m_size{0};
};

struct MediaRecord
{
  int64_t startTime{0};
  int64_t sizeInBytes{0};
  int duration{0};
  int playCount{0};
  int lastPlayedPosition{0};
  int providerUniqueId{PVR_PROVIDER_INVALID_UID};
  int genreType{0};
  int genreSubType{0};
  int year{0};
  int episodeNumber{EPG_TAG_INVALID_SERIES_EPISODE};
  int episodePartNumber{EPG_TAG_INVALID_SERIES_EPISODE};
  int seasonNumber{EPG_TAG_INVALID_SERIES_EPISODE};
  int tvgShift{0};
  uint32_t propsIndex{NOT_FOUND};
  int idHash{0};
  bool radio{false};
  bool isNew{false};
  bool premiere{false};
  std::string_view title;
  std::string_view m3uName;
  std::string_view folderTitle;
  std::string_view streamURL;
  std::string_view iconPath;
  std::string_view directory;
  std::string_view tvgId;
  std::string_view providerName;
  std::string_view inputStreamName;
  std::string_view genreString;
  std::string_view episodeName;
  std::string_view plot;
  std::string_view plotOutline;
  std::string_view firstAired;
};

const char* CStr(std::string_view text)
{
  return text.empty() ? "" : text.data();
}

void AppendView(std::string& target, std::string_view text)
{
  if (!text.empty())
    target.append(text.data(), text.size());
}

void SetRecordString(StringArena& arena,
                     std::string_view& field,
                     std::string_view value,
                     bool intern = false)
{
  if (field == value)
    return;
  field = intern ? arena.Intern(value) : arena.Add(value);
}

int GenerateMediaEntryId(const char* providerName, const char* streamUrl)
{
  std::string concat(providerName);
  concat.append(streamUrl);

  const char* calcString = concat.c_str();
  int iId = 0;
  int c;
  while ((c = *calcString++))
    iId = ((iId << 5) + iId) + c; /* iId * 33 + c */

  return abs(iId);
}

std::string BuildMediaEntryId(const MediaRecord& rec)
{
  std::string id = std::to_string(rec.idHash);
  id.reserve(id.size() + 1 + rec.directory.size() + rec.m3uName.size());
  id.push_back('-');
  AppendView(id, rec.directory);
  AppendView(id, rec.m3uName);
  return id;
}

void UpdateFolderTitle(MediaRecord& rec, StringArena& arena)
{
  const std::string folderTitle = MediaEntry::ExtractFolderTitle(std::string(rec.title));
  if (folderTitle == rec.title)
    rec.folderTitle = rec.title;
  else
    rec.folderTitle = arena.Intern(folderTitle);
}

bool ApplyGenreMapping(MediaRecord& rec, const std::vector<EpgGenre>& genreMappings)
{
  if (genreMappings.empty())
    return false;

  for (const auto& genre : StringUtils::Split(std::string(rec.genreString), EPG_STRING_TOKEN_SEPARATOR))
  {
    if (genre.empty())
      continue;

    for (const auto& genreMapping : genreMappings)
    {
      if (StringUtils::EqualsNoCase(genreMapping.GetGenreString(), genre))
      {
        rec.genreType = genreMapping.GetGenreType();
        rec.genreSubType = genreMapping.GetGenreSubType();
        return true;
      }
    }
  }

  return false;
}

MediaEntry CreateEntryFromRecord(const MediaRecord& rec,
                                 const std::shared_ptr<InstanceSettings>& settings,
                                 const std::map<std::string, std::string>* properties)
{
  MediaEntry entry{settings};
  entry.SetMediaEntryId(BuildMediaEntryId(rec));
  entry.SetRadio(rec.radio);
  entry.SetStartTime(static_cast<time_t>(rec.startTime));
  entry.SetDuration(rec.duration);
  entry.SetPlayCount(rec.playCount);
  entry.SetLastPlayedPosition(rec.lastPlayedPosition);
  entry.SetStreamURL(std::string(rec.streamURL));
  entry.SetProviderName(std::string(rec.providerName));
  entry.SetProviderUniqueId(rec.providerUniqueId);
  entry.SetDirectory(std::string(rec.directory));
  entry.SetSizeInBytes(rec.sizeInBytes);
  entry.SetM3UName(std::string(rec.m3uName));
  entry.SetTvgId(std::string(rec.tvgId));
  entry.SetTvgName(std::string(rec.tvgId));
  entry.SetTvgShift(rec.tvgShift);
  entry.SetInputStreamName(std::string(rec.inputStreamName));
  entry.SetTitle(std::string(rec.title));
  entry.SetEpisodeName(std::string(rec.episodeName));
  entry.SetPlot(std::string(rec.plot));
  entry.SetPlotOutline(std::string(rec.plotOutline));
  entry.SetIconPath(std::string(rec.iconPath));
  entry.SetGenreString(std::string(rec.genreString));
  entry.SetFirstAired(std::string(rec.firstAired));
  entry.SetGenreType(rec.genreType);
  entry.SetGenreSubType(rec.genreSubType);
  entry.SetYear(rec.year);
  entry.SetEpisodeNumber(rec.episodeNumber);
  entry.SetEpisodePartNumber(rec.episodePartNumber);
  entry.SetSeasonNumber(rec.seasonNumber);
  entry.SetNew(rec.isNew);
  entry.SetPremiere(rec.premiere);
  if (properties)
  {
    for (const auto& [name, value] : *properties)
      entry.AddProperty(name, value);
  }
  return entry;
}

void UpdateToKodiRecording(const MediaRecord& rec,
                           const std::string& mediaEntryId,
                           bool isInVirtualMediaEntryFolder,
                           const std::shared_ptr<InstanceSettings>& settings,
                           kodi::addon::PVRRecording& left)
{
  left.SetTitle(MediaEntry::CreateTitle(std::string(rec.title), rec.seasonNumber, rec.episodeNumber, settings));
  if (!rec.plotOutline.empty())
    left.SetPlotOutline(std::string(rec.plotOutline));
  if (!rec.plot.empty())
    left.SetPlot(std::string(rec.plot));
  left.SetYear(rec.year);
  if (!rec.iconPath.empty())
    left.SetIconPath(std::string(rec.iconPath));
  left.SetGenreType(rec.genreType);
  left.SetGenreSubType(rec.genreSubType);
  if (!rec.genreString.empty())
    left.SetGenreDescription(std::string(rec.genreString));
  left.SetSeriesNumber(rec.seasonNumber);
  left.SetEpisodeNumber(rec.episodeNumber);
  left.SetEpisodePartNumber(rec.episodePartNumber);
  if (!rec.episodeName.empty())
    left.SetEpisodeName(std::string(rec.episodeName));
  if (!rec.firstAired.empty())
    left.SetFirstAired(std::string(rec.firstAired));
  int iFlags = EPG_TAG_FLAG_UNDEFINED;
  if (rec.isNew)
    iFlags |= EPG_TAG_FLAG_IS_NEW;
  if (rec.premiere)
    iFlags |= EPG_TAG_FLAG_IS_PREMIERE;
  left.SetFlags(iFlags);

  left.SetRecordingId(mediaEntryId);
  left.SetRecordingTime(static_cast<time_t>(rec.startTime));
  left.SetDuration(rec.duration);
  left.SetPlayCount(rec.playCount);
  left.SetLastPlayedPosition(rec.lastPlayedPosition);
  if (!rec.providerName.empty())
    left.SetProviderName(std::string(rec.providerName));
  left.SetClientProviderUid(rec.providerUniqueId);
  if (rec.radio)
    left.SetChannelType(PVR_RECORDING_CHANNEL_TYPE_RADIO);
  else
    left.SetChannelType(PVR_RECORDING_CHANNEL_TYPE_TV);
  left.SetSizeInBytes(rec.sizeInBytes);

  std::string newDirectory = MediaEntry::FixPath(std::string(rec.directory));
  if (settings->GroupMediaByTitle() && isInVirtualMediaEntryFolder)
  {
    const std::string folderTitle(rec.folderTitle);
    if (!MediaEntry::LastPathSegmentEquals(newDirectory, folderTitle))
      newDirectory = StringUtils::Format("%s%s/", newDirectory.c_str(), folderTitle.c_str());

    if (settings->GroupMediaBySeason() && rec.seasonNumber != EPG_TAG_INVALID_SERIES_EPISODE)
      newDirectory = StringUtils::Format("%s%s/", newDirectory.c_str(), MediaEntry::GetSeasonPrefix(rec.seasonNumber).c_str());
  }

  left.SetDirectory(newDirectory);
}
} // unnamed namespace

struct Media::Impl
{
  std::vector<MediaRecord> records;
  StringArena arena;
  FlatIndex idIndex;
  FlatIndex m3uNameIndex;
  FlatIndex tvgIdIndex;
  FlatCounter folderTitleCounts;
  bool folderTitleCountsBuilt{false};
  std::vector<std::map<std::string, std::string>> propertySets;
  std::vector<EpgGenre> genreMappings;
  bool haveMediaTypes{false};
};

Media::Media(std::shared_ptr<iptvsimple::InstanceSettings>& settings)
  : m_impl(std::make_unique<Impl>()), m_settings(settings)
{
}

Media::~Media() = default;

size_t Media::GetMediaChunk(size_t first, size_t count, std::vector<kodi::addon::PVRRecording>& kodiRecordings)
{
  kodiRecordings.clear();
  if (first >= m_impl->records.size())
    return 0;

  // A shared folder title means a virtual folder. Counting the titles once keeps the
  // per-entry folder check a lookup instead of a scan of every entry for every entry.
  if (!m_impl->folderTitleCountsBuilt)
  {
    m_impl->folderTitleCounts.Clear();
    for (const MediaRecord& rec : m_impl->records)
      m_impl->folderTitleCounts.Increment(HashBytes(rec.folderTitle));
    m_impl->folderTitleCountsBuilt = true;
  }

  const size_t end = std::min(first + count, m_impl->records.size());
  kodiRecordings.reserve(end - first);

  for (size_t index = first; index < end; index++)
  {
    const MediaRecord& rec = m_impl->records[index];
    const std::string mediaEntryId = BuildMediaEntryId(rec);
    Logger::Log(LEVEL_DEBUG, "%s - Transfer mediaEntry '%s', MediaEntry Id '%s'", __func__, CStr(rec.title), mediaEntryId.c_str());
    kodi::addon::PVRRecording& kodiRecording = kodiRecordings.emplace_back();

    const bool isInVirtualMediaEntryFolder = m_impl->folderTitleCounts.Get(HashBytes(rec.folderTitle)) > 1;
    if (isInVirtualMediaEntryFolder)
      Logger::Log(LEVEL_DEBUG, "%s Found MediaEntry title twice '%s' in media vector!", __func__, CStr(rec.folderTitle));

    UpdateToKodiRecording(rec, mediaEntryId, isInVirtualMediaEntryFolder, m_settings, kodiRecording);
  }

  return end - first;
}

void Media::ShrinkToFit()
{
  m_impl->records.shrink_to_fit();
}

void Media::ClearFolderTitleCounts()
{
  m_impl->folderTitleCounts.Clear();
  m_impl->folderTitleCountsBuilt = false;
}

int Media::GetNumMedia() const
{
  return static_cast<int>(m_impl->records.size());
}

void Media::Clear()
{
  m_impl->records.clear();
  m_impl->records.shrink_to_fit();
  m_impl->arena = StringArena();
  m_impl->idIndex.Clear();
  m_impl->m3uNameIndex.Clear();
  m_impl->tvgIdIndex.Clear();
  m_impl->folderTitleCounts.Clear();
  m_impl->folderTitleCountsBuilt = false;
  m_impl->propertySets.clear();
  m_impl->haveMediaTypes = false;
}

bool Media::AddMediaEntry(MediaEntry& entry, std::vector<int>& groupIdList, ChannelGroups& channelGroups, bool channelHadGroups)
{
  // If we have no groups set for this media check it that's ok before adding it.
  // Note that TV is a proxy for Media. There is no concept of radio for media
  if (m_settings->AllowTVChannelGroupsOnly() && groupIdList.empty())
    return false;

  const int idHash = GenerateMediaEntryId(entry.GetProviderName().c_str(),
                                          entry.GetStreamURL().c_str());
  const std::string& name = !entry.GetM3UName().empty() ? entry.GetM3UName() : entry.GetTitle();
  std::string mediaEntryId = std::to_string(idHash);
  mediaEntryId.push_back('-');
  mediaEntryId.append(entry.GetDirectory());
  mediaEntryId.append(name);

  // Media Ids must be unique
  if (m_impl->idIndex.Find(HashBytes(mediaEntryId)) != NOT_FOUND)
    return false;

  bool belongsToGroup = false;
  for (int myGroupId : groupIdList)
  {
    if (channelGroups.GetChannelGroup(myGroupId) != nullptr)
      belongsToGroup = true;
  }

  // We only care if a media entry belongs to a group if it had groups to begin with
  // Note that a channel can have had groups but no have no groups valid currently.
  if (!belongsToGroup && channelHadGroups)
    return false;

  StringArena& arena = m_impl->arena;
  MediaRecord rec;
  rec.startTime = static_cast<int64_t>(entry.GetStartTime());
  rec.sizeInBytes = entry.GetSizeInBytes();
  rec.duration = entry.GetDuration();
  rec.playCount = entry.GetPlayCount();
  rec.lastPlayedPosition = entry.GetLastPlayedPosition();
  rec.providerUniqueId = entry.GetProviderUniqueId();
  rec.genreType = entry.GetGenreType();
  rec.genreSubType = entry.GetGenreSubType();
  rec.year = entry.GetYear();
  rec.episodeNumber = entry.GetEpisodeNumber();
  rec.episodePartNumber = entry.GetEpisodePartNumber();
  rec.seasonNumber = entry.GetSeasonNumber();
  rec.tvgShift = entry.GetTvgShift();
  rec.idHash = idHash;
  rec.radio = entry.IsRadio();
  rec.isNew = entry.IsNew();
  rec.premiere = entry.IsPremiere();

  rec.title = arena.Add(entry.GetTitle());
  rec.m3uName = (entry.GetM3UName().empty() || entry.GetM3UName() == entry.GetTitle())
                    ? rec.title
                    : arena.Intern(entry.GetM3UName());
  if (entry.GetFolderTitle().empty() || entry.GetFolderTitle() == entry.GetTitle())
    rec.folderTitle = rec.title;
  else
    rec.folderTitle = arena.Intern(entry.GetFolderTitle());
  rec.streamURL = arena.Add(entry.GetStreamURL());
  rec.iconPath = arena.Intern(entry.GetIconPath());
  rec.directory = arena.Intern(entry.GetDirectory());
  rec.tvgId = arena.Intern(entry.GetTvgId());
  rec.providerName = arena.Intern(entry.GetProviderName());
  rec.inputStreamName = arena.Intern(entry.GetInputStreamName());
  rec.genreString = arena.Add(entry.GetGenreString());
  rec.episodeName = arena.Add(entry.GetEpisodeName());
  rec.plot = arena.Add(entry.GetPlot());
  rec.plotOutline = arena.Add(entry.GetPlotOutline());
  rec.firstAired = arena.Add(entry.GetFirstAired());
  if (!entry.GetProperties().empty())
  {
    rec.propsIndex = static_cast<uint32_t>(m_impl->propertySets.size());
    m_impl->propertySets.emplace_back(entry.GetProperties());
  }

  const uint32_t index = static_cast<uint32_t>(m_impl->records.size());
  m_impl->records.push_back(rec);
  m_impl->idIndex.Insert(HashBytes(mediaEntryId), index);

  // Index the names used by HasMediaEntry, keeping the first entry for a repeated key
  // exactly as the scans returned the first matching entry.
  if (!rec.m3uName.empty())
    m_impl->m3uNameIndex.Insert(HashLowered(rec.m3uName), index);
  if (!rec.tvgId.empty())
    m_impl->tvgIdIndex.Insert(HashLowered(rec.tvgId), index);

  return true;
}

const MediaEntry Media::GetMediaEntry(const kodi::addon::PVRRecording& recording)
{
  Logger::Log(LEVEL_INFO, "%s", __func__);

  const uint32_t index = m_impl->idIndex.Find(HashBytes(recording.GetRecordingId()));
  if (index == NOT_FOUND)
    return MediaEntry{m_settings};

  const MediaRecord& rec = m_impl->records[index];
  return CreateEntryFromRecord(rec, m_settings,
                               rec.propsIndex != NOT_FOUND ? &m_impl->propertySets[rec.propsIndex]
                                                           : nullptr);
}

const std::string Media::GetMediaEntryURL(const kodi::addon::PVRRecording& recording)
{
  Logger::Log(LEVEL_INFO, "%s", __func__);

  const uint32_t index = m_impl->idIndex.Find(HashBytes(recording.GetRecordingId()));
  if (index != NOT_FOUND)
    return std::string(m_impl->records[index].streamURL);

  return "";
}

bool Media::HasMediaEntry(const std::string& id, const std::string& displayName) const
{
  if (m_impl->tvgIdIndex.Find(HashLowered(id)) != NOT_FOUND)
    return true;

  if (displayName.empty())
    return false;

  static const std::regex spaceToUnderscore(" ");
  const std::string convertedDisplayName = std::regex_replace(displayName, spaceToUnderscore, "_");

  if (m_impl->tvgIdIndex.Find(HashLowered(displayName)) != NOT_FOUND ||
      m_impl->tvgIdIndex.Find(HashLowered(convertedDisplayName)) != NOT_FOUND)
    return true;

  return m_impl->m3uNameIndex.Find(HashLowered(displayName)) != NOT_FOUND;
}

void Media::SetGenreMappings(std::vector<iptvsimple::data::EpgGenre>& genreMappings)
{
  m_impl->genreMappings = genreMappings;
}

std::string_view Media::GetTvgId(size_t index) const
{
  return index < m_impl->records.size() ? m_impl->records[index].tvgId : std::string_view();
}

std::string_view Media::GetTvgName(size_t index) const
{
  return index < m_impl->records.size() ? m_impl->records[index].tvgId : std::string_view();
}

std::string_view Media::GetM3UName(size_t index) const
{
  return index < m_impl->records.size() ? m_impl->records[index].m3uName : std::string_view();
}

int Media::GetTvgShift(size_t index) const
{
  return index < m_impl->records.size() ? m_impl->records[index].tvgShift : 0;
}

void Media::UpdateFromEpg(size_t index, const data::EpgEntry& epgEntry, const std::vector<data::EpgGenre>& genreMappings)
{
  if (index >= m_impl->records.size())
    return;

  MediaRecord& rec = m_impl->records[index];
  StringArena& arena = m_impl->arena;

  rec.startTime = static_cast<int64_t>(epgEntry.GetStartTime());
  rec.duration = static_cast<int>(epgEntry.GetEndTime() - epgEntry.GetStartTime());
  rec.genreType = epgEntry.GetGenreType();
  rec.genreSubType = epgEntry.GetGenreSubType();
  rec.year = epgEntry.GetYear();
  rec.episodeNumber = epgEntry.GetEpisodeNumber();
  rec.episodePartNumber = epgEntry.GetEpisodePartNumber();
  rec.seasonNumber = epgEntry.GetSeasonNumber();
  SetRecordString(arena, rec.firstAired, epgEntry.GetFirstAired());
  SetRecordString(arena, rec.title, epgEntry.GetTitle());
  SetRecordString(arena, rec.episodeName, epgEntry.GetEpisodeName());
  SetRecordString(arena, rec.plotOutline, epgEntry.GetPlotOutline());
  SetRecordString(arena, rec.plot, epgEntry.GetPlot());
  if (!epgEntry.GetIconPath().empty())
    SetRecordString(arena, rec.iconPath, epgEntry.GetIconPath(), true);
  SetRecordString(arena, rec.genreString, epgEntry.GetGenreString());
  if (ApplyGenreMapping(rec, genreMappings))
  {
    if (m_settings->UseEpgGenreTextWhenMapping())
    {
      // Setting this value in sub type allows custom text to be displayed
      // while still sending the type used for EPG colour
      rec.genreSubType = EPG_GENRE_USE_STRING;
    }
  }
  else
  {
    rec.genreType = EPG_GENRE_USE_STRING;
  }
  rec.isNew = epgEntry.IsNew();
  rec.premiere = epgEntry.IsPremiere();
  UpdateFolderTitle(rec, arena);
}

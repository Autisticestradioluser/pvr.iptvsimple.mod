/*
 *  Copyright (C) 2005-2021 Team Kodi (https://kodi.tv)
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSE.md for more information.
 */

#pragma once

#include "Channels.h"
#include "InstanceSettings.h"
#include "data/ChannelGroup.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <kodi/addon-instance/pvr/ChannelGroups.h>

namespace iptvsimple
{
  class ChannelGroups
  {
  public:
    ChannelGroups(const iptvsimple::Channels& channels, std::shared_ptr<iptvsimple::InstanceSettings>& settings);

    int GetChannelGroupsAmount() const;
    PVR_ERROR GetChannelGroups(kodi::addon::PVRChannelGroupsResultSet& results, bool radio) const;
    PVR_ERROR GetChannelGroupMembers(const kodi::addon::PVRChannelGroup& group, kodi::addon::PVRChannelGroupMembersResultSet& results);

    int AddChannelGroup(iptvsimple::data::ChannelGroup& channelGroup);
    iptvsimple::data::ChannelGroup* GetChannelGroup(int uniqueId);
    iptvsimple::data::ChannelGroup* FindChannelGroup(const std::string& name);
    const std::vector<data::ChannelGroup>& GetChannelGroupsList() const { return m_channelGroups; }
    bool Init();
    void Clear();
    bool CheckChannelGroupAllowed(iptvsimple::data::ChannelGroup& newChannelGroup);
    void ChannelGroupsLoadFailed() { m_channelGroupsLoadFailed = true; };
    void RemoveEmptyGroups();

  private:
    const iptvsimple::Channels& m_channels;
    std::vector<iptvsimple::data::ChannelGroup> m_channelGroups;

    // Groups already resolved by name during this load, mapped to their unique id and radio
    // flag. A large playlist names the same group for every one of its entries, and adding a
    // group rescans the whole list for the existing one each time; the cache makes the repeat
    // a lookup. The radio flag travels with the id because a name can name both a TV group
    // and a Radio group.
    std::unordered_map<std::string, std::pair<int, bool>> m_groupNameCache;

    bool m_channelGroupsLoadFailed = false;

    int m_groupBackendOrderPosition;

    std::shared_ptr<iptvsimple::InstanceSettings> m_settings;
  };
} //namespace iptvsimple

// comic_core.cpp - pure vote logic for the German Confederation.
#include "comic_core.h"

#include <algorithm>

namespace comic {

bool IsCandidate(const std::vector<Candidate>& candidates, const std::string& tag) {
    if (tag.empty())
        return false;
    for (const auto& candidate : candidates)
        if (candidate.tag == tag)
            return true;
    return false;
}

std::string DefaultLeader(const std::vector<Candidate>& candidates,
                          const std::string& preferredTag) {
    if (candidates.empty())
        return std::string();
    if (IsCandidate(candidates, preferredTag))
        return preferredTag;
    return candidates.front().tag;
}

namespace {

// Among the candidates tied at `best`, prefer the default leader, then the
// engine order. This keeps ties deterministic.
const Candidate* PickTied(const std::vector<Candidate>& candidates,
                           const std::vector<int>& scores,
                           int best,
                           const std::string& defaultTag) {
    const Candidate* first = nullptr;
    const Candidate* preferred = nullptr;
    for (size_t i = 0; i < candidates.size(); ++i) {
        if (scores[i] != best)
            continue;
        if (!first)
            first = &candidates[i];
        if (candidates[i].tag == defaultTag)
            preferred = &candidates[i];
    }
    return preferred ? preferred : first;
}

} // namespace

VoteResult ComputeVotes(const VoteInput& input) {
    VoteResult result;
    const std::string fallback = DefaultLeader(input.candidates, input.defaultCandidateTag);
    result.leaderTag = fallback;
    result.provisional = !input.playerTag.empty() && input.playerVoteTag.empty();

    if (input.candidates.empty()) {
        for (const auto& member : input.members)
            result.votes.push_back(MemberVote{member.tag, std::string(), VoteReason::Abstain, 0});
        return result;
    }

    std::vector<int> tally(input.candidates.size(), 0);

    for (const auto& member : input.members) {
        MemberVote vote;
        vote.memberTag = member.tag;

        if (member.isPlayer && !member.tag.empty()) {
            if (IsCandidate(input.candidates, input.playerVoteTag)) {
                vote.voteTag = input.playerVoteTag;
                vote.reason = VoteReason::Player;
            } else {
                vote.reason = VoteReason::Abstain;
            }
        } else if (IsCandidate(input.candidates, member.tag)) {
            // A candidate backs itself; this keeps a German Great Power from
            // being pulled into a rival's sphere vote contrary to its interest.
            vote.voteTag = member.tag;
            vote.reason = VoteReason::Self;
        } else if (IsCandidate(input.candidates, member.sphereLeaderTag)) {
            vote.voteTag = member.sphereLeaderTag;
            vote.reason = VoteReason::Sphere;
        } else if (input.opinion) {
            std::vector<int> scores(input.candidates.size(), 0);
            int best = 0;
            for (size_t i = 0; i < input.candidates.size(); ++i)
                scores[i] = input.opinion(member.tag, input.candidates[i].tag);
            best = *std::max_element(scores.begin(), scores.end());
            const Candidate* picked = PickTied(input.candidates, scores, best, fallback);
            vote.voteTag = picked->tag;
            vote.score = best;
            vote.reason = (picked->tag == fallback) ? VoteReason::Default : VoteReason::Relations;
        } else {
            vote.voteTag = fallback;
            vote.reason = VoteReason::Default;
        }

        if (!vote.voteTag.empty()) {
            for (size_t i = 0; i < input.candidates.size(); ++i) {
                if (input.candidates[i].tag == vote.voteTag) {
                    ++tally[i];
                    break;
                }
            }
        }
        result.votes.push_back(vote);
    }

    int best = 0;
    int winners = 0;
    for (int count : tally) {
        if (count > best)
            best = count;
    }
    for (int count : tally)
        if (count == best)
            ++winners;

    result.leaderVotes = best;
    result.tie = winners > 1;
    result.leaderTag = PickTied(input.candidates, tally, best, fallback)->tag;
    return result;
}

} // namespace comic

// Host tests for the pure German Confederation vote logic.
// Build: g++ -std=c++17 -Wall -Wextra -Werror comic_core.cpp tests/comic_core_tests.cpp
#include "../comic_core.h"

#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(condition)                                                                 \
    do {                                                                                 \
        if (!(condition)) {                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);             \
            ++g_failures;                                                                \
        }                                                                                \
    } while (0)

comic::MemberState Member(const std::string& tag, bool greatPower = false,
                          const std::string& sphere = "", bool player = false) {
    comic::MemberState member;
    member.tag = tag;
    member.name = tag;
    member.greatPower = greatPower;
    member.sphereLeaderTag = sphere;
    member.isPlayer = player;
    return member;
}

comic::Candidate Candidate(const std::string& tag) {
    return comic::Candidate{tag, tag};
}

using Opinions = std::map<std::pair<std::string, std::string>, int>;

void Set(Opinions& opinions, const std::string& member, const std::string& candidate, int value) {
    opinions[{member, candidate}] = value;
}

comic::VoteInput Input(const std::vector<comic::MemberState>& members,
                       const std::vector<comic::Candidate>& candidates,
                       const std::string& defaultTag,
                       const Opinions& opinions,
                       const std::string& playerTag = "",
                       const std::string& playerVote = "") {
    comic::VoteInput input;
    input.members = members;
    input.candidates = candidates;
    input.defaultCandidateTag = defaultTag;
    input.playerTag = playerTag;
    input.playerVoteTag = playerVote;
    input.opinion = [opinions](const std::string& member, const std::string& candidate) {
        const auto it = opinions.find({member, candidate});
        return it == opinions.end() ? 0 : it->second;
    };
    return input;
}

const comic::MemberVote* FindVote(const comic::VoteResult& result, const std::string& tag) {
    for (const auto& vote : result.votes)
        if (vote.memberTag == tag)
            return &vote;
    return nullptr;
}

void TestSphereBeatsRelations() {
    const std::vector<comic::MemberState> members = {
        Member("AUS", true), Member("PRU", true), Member("BAV", false, "AUS")};
    Opinions opinions;
    Set(opinions, "BAV", "AUS", -20);
    Set(opinions, "BAV", "PRU", 200);
    const auto result = comic::ComputeVotes(Input(members, {Candidate("AUS"), Candidate("PRU")}, "AUS", opinions));
    const auto* bav = FindVote(result, "BAV");
    CHECK(bav && bav->voteTag == "AUS");
    CHECK(bav && bav->reason == comic::VoteReason::Sphere);
}

void TestRelationsPickTheBestOpinion() {
    const std::vector<comic::MemberState> members = {
        Member("AUS", true), Member("PRU", true), Member("SAX")};
    Opinions opinions;
    Set(opinions, "SAX", "AUS", 10);
    Set(opinions, "SAX", "PRU", 90);
    const auto result = comic::ComputeVotes(Input(members, {Candidate("AUS"), Candidate("PRU")}, "AUS", opinions));
    const auto* sax = FindVote(result, "SAX");
    CHECK(sax && sax->voteTag == "PRU");
    CHECK(sax && sax->reason == comic::VoteReason::Relations);
    CHECK(sax && sax->score == 90);
}

void TestRelationsTieFallsBackToDefault() {
    const std::vector<comic::MemberState> members = {
        Member("AUS", true), Member("PRU", true), Member("BAD")};
    Opinions opinions;
    Set(opinions, "BAD", "AUS", 25);
    Set(opinions, "BAD", "PRU", 25);
    const auto result = comic::ComputeVotes(Input(members, {Candidate("AUS"), Candidate("PRU")}, "AUS", opinions));
    const auto* bad = FindVote(result, "BAD");
    CHECK(bad && bad->voteTag == "AUS");
    CHECK(bad && bad->reason == comic::VoteReason::Default);
}

void TestCandidateVotesForItself() {
    const std::vector<comic::MemberState> members = {Member("AUS", true), Member("PRU", true)};
    Opinions opinions;
    Set(opinions, "PRU", "AUS", 100);
    const auto result = comic::ComputeVotes(Input(members, {Candidate("AUS"), Candidate("PRU")}, "AUS", opinions));
    const auto* pru = FindVote(result, "PRU");
    CHECK(pru && pru->voteTag == "PRU");
    CHECK(pru && pru->reason == comic::VoteReason::Self);
}

void TestPlayerVoteOverridesAi() {
    const std::vector<comic::MemberState> members = {
        Member("AUS", true), Member("PRU", true), Member("BAV", false, "", true)};
    Opinions opinions;
    Set(opinions, "BAV", "AUS", 100);
    const auto result = comic::ComputeVotes(
        Input(members, {Candidate("AUS"), Candidate("PRU")}, "AUS", opinions, "BAV", "PRU"));
    const auto* bav = FindVote(result, "BAV");
    CHECK(bav && bav->voteTag == "PRU");
    CHECK(bav && bav->reason == comic::VoteReason::Player);
    CHECK(!result.provisional);
}

void TestPlayerNotVotedIsProvisional() {
    const std::vector<comic::MemberState> members = {
        Member("AUS", true), Member("PRU", true), Member("BAV", false, "", true)};
    const auto result = comic::ComputeVotes(
        Input(members, {Candidate("AUS"), Candidate("PRU")}, "AUS", {}, "BAV"));
    const auto* bav = FindVote(result, "BAV");
    CHECK(bav && bav->reason == comic::VoteReason::Abstain);
    CHECK(result.provisional);
}

void TestDefaultLeaderFallsBackToFirstCandidate() {
    const std::vector<comic::MemberState> members = {Member("PRU", true), Member("SAX")};
    const auto result = comic::ComputeVotes(
        Input(members, {Candidate("PRU")}, "AUS", {}));
    CHECK(result.leaderTag == "PRU");
    CHECK(result.leaderVotes == 2); // both members vote for the only candidate
}

void TestNoCandidatesAbstains() {
    const std::vector<comic::MemberState> members = {Member("AUS"), Member("PRU")};
    const auto result = comic::ComputeVotes(Input(members, {}, "AUS", {}));
    CHECK(result.leaderTag.empty());
    CHECK(result.votes.size() == 2);
    for (const auto& vote : result.votes)
        CHECK(vote.reason == comic::VoteReason::Abstain && vote.voteTag.empty());
}

void TestTieWithoutDefaultUsesCandidateOrder() {
    const std::vector<comic::MemberState> members = {Member("AUS", true), Member("PRU", true)};
    const auto result = comic::ComputeVotes(
        Input(members, {Candidate("PRU"), Candidate("AUS")}, "", {}));
    // Each candidate votes for itself: 1-1 tie; PRU is first in the list.
    CHECK(result.tie);
    CHECK(result.leaderTag == "PRU");
}

void TestOneVotePerMember() {
    const std::vector<comic::MemberState> members = {
        Member("AUS", true), Member("PRU", true), Member("BAV"), Member("SAX")};
    const auto result = comic::ComputeVotes(
        Input(members, {Candidate("AUS"), Candidate("PRU")}, "AUS", {}));
    CHECK(result.votes.size() == members.size());
    for (const auto& member : members) {
        int count = 0;
        for (const auto& vote : result.votes)
            if (vote.memberTag == member.tag)
                ++count;
        CHECK(count == 1);
    }
}

} // namespace

int main() {
    TestSphereBeatsRelations();
    TestRelationsPickTheBestOpinion();
    TestRelationsTieFallsBackToDefault();
    TestCandidateVotesForItself();
    TestPlayerVoteOverridesAi();
    TestPlayerNotVotedIsProvisional();
    TestDefaultLeaderFallsBackToFirstCandidate();
    TestNoCandidatesAbstains();
    TestTieWithoutDefaultUsesCandidateOrder();
    TestOneVotePerMember();
    if (g_failures) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("comic_core_tests: ALL OK\n");
    return 0;
}

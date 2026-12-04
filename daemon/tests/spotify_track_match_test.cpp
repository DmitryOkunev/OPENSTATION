#include "net/spotify_track_match.hpp"

#include <cassert>

int main() {
    using namespace openstation;
    const SpotifyTrackRequest get_lucky{"Гет Лаки группы Дафт Панк", "Get Lucky", "Daft Punk"};
    assert(get_lucky.search_term() == "track:Get Lucky artist:Daft Punk");
    assert(spotify_track_matches(get_lucky, "Get Lucky (feat. Pharrell Williams and Nile Rodgers)",
                                 {"Daft Punk", "Pharrell Williams", "Nile Rodgers"}));
    assert(!spotify_track_matches(get_lucky, "Supa", {"Ghetto Dogs"}));
    assert(!spotify_track_matches(get_lucky, "Get Lucky", {"Cover Band"}));
    assert(!spotify_track_matches({"Гет Лаки группы Дафт Панк", "", ""}, "Supa", {"Ghetto Dogs"}));
    assert(spotify_track_matches({"Get Lucky Daft Punk", "", ""}, "Get Lucky (Radio Edit)", {"Daft Punk"}));
    assert(spotify_track_matches({"", "Ёлка", "Певец"}, "ёлка", {"ПЕВЕЦ"}));
    assert(spotify_track_matches({"", "", "Björk"}, "Human Behaviour", {"Björk"}));
    assert(!spotify_track_matches({"", "", "Björk"}, "Human Behaviour", {"Different Artist"}));
    assert(spotify_track_matches({"", "Get Lucky - Live", "Daft Punk"}, "Get Lucky - Live", {"Daft Punk"}));
    assert(!spotify_track_matches({"", "Get Lucky - Live", "Daft Punk"}, "Get Lucky", {"Daft Punk"}));
    const SpotifyTrackRequest biirtman{"Biirtman", "", "Biirtman"};
    auto retry = biirtman;
    retry.artist = spotify_collapse_vowels(retry.artist);
    assert(retry.search_term() == "artist:Birtman");
    assert(spotify_collapse_vowels("artist:Björk") == "artist:Björk");
    assert(spotify_track_matches(biirtman, "Катя Лель", {"БИРТМАН"}));
    assert(!spotify_track_matches(biirtman, "Crystalline", {"Björk"}));
    assert(!spotify_track_matches({"", "Good", "Biirtman"}, "God", {"БИРТМАН"}));
    assert(!spotify_track_matches(biirtman, "Supa", {"Ghetto Dogs"}));
    assert(spotify_track_matches({"Katya Lel Birtman", "", ""}, "Катя Лель", {"БИРТМАН"}));
}

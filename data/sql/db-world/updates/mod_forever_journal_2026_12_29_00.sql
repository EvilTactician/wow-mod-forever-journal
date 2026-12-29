-- mod-forever-journal: mod-individual-progression's 40 player Naxxramas has Four Horsemen of its own
-- (351037-351040); the level 80 ones are fought on 10 and 25 player only.

DELETE FROM `mod_forever_journal_boss_extra` WHERE `MapID` = 533 AND `Bit` = 8 AND `Kind` = 0;
INSERT INTO `mod_forever_journal_boss_extra` (`MapID`, `Bit`, `Kind`, `Difficulty`, `Entry`, `Flags`, `Comment`) VALUES
(533, 8, 0, 0, 16063, 0, 'Naxx Four Horsemen: Sir Zeliek (10)'),
(533, 8, 0, 0, 16064, 0, 'Naxx Four Horsemen: Thane Korth''azz (10)'),
(533, 8, 0, 0, 16065, 0, 'Naxx Four Horsemen: Lady Blaumeux (10)'),
(533, 8, 0, 0, 30549, 0, 'Naxx Four Horsemen: Baron Rivendare (10)'),
(533, 8, 0, 1, 16063, 0, 'Naxx Four Horsemen: Sir Zeliek (25)'),
(533, 8, 0, 1, 16064, 0, 'Naxx Four Horsemen: Thane Korth''azz (25)'),
(533, 8, 0, 1, 16065, 0, 'Naxx Four Horsemen: Lady Blaumeux (25)'),
(533, 8, 0, 1, 30549, 0, 'Naxx Four Horsemen: Baron Rivendare (25)'),
(533, 8, 0, 2, 351037, 0, 'Naxx Four Horsemen: Highlord Mograine (40, individual progression)'),
(533, 8, 0, 2, 351038, 0, 'Naxx Four Horsemen: Sir Zeliek (40, individual progression)'),
(533, 8, 0, 2, 351039, 0, 'Naxx Four Horsemen: Thane Korth''azz (40, individual progression)'),
(533, 8, 0, 2, 351040, 0, 'Naxx Four Horsemen: Lady Blaumeux (40, individual progression)');

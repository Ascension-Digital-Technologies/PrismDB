-- v61 MySQL import fixture
CREATE DATABASE IF NOT EXISTS `app`;
USE `app`;
CREATE TABLE `users` (id BIGINT PRIMARY KEY AUTO_INCREMENT, name VARCHAR(80), profile JSON, created_at DATETIME DEFAULT CURRENT_TIMESTAMP);
ALTER TABLE `users` ADD INDEX `idx_name` (`name`);
INSERT IGNORE INTO `users` VALUES (1, 'Mario', '{""tier"": ""admin""}', NOW());
REPLACE INTO `users` VALUES (1, 'Mario V', '{""tier"": ""owner""}', NOW());
SELECT * FROM `users` LIMIT 5,10;
